#include "hamlib_tx_stream.h"
#include "hamlib_rx_stream.h"
#include "hamlib/rig_state.h"
#include <cassert>
#include <cstdarg>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <winsock2.h>

extern "C" {
#include "stream_proto.h"
void rig_debug(enum rig_debug_level_e, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
}
}

int main()
{
    WSADATA data;
    assert(WSAStartup(MAKEWORD(2, 2), &data) == 0);
    {
        static rig_caps caps = {};
        static rig_state state = {};
        RIG rig = {};
        rig.caps = &caps;
        rig.state_addr = &state;
        HamlibCatPtt ptt(true);
        HamlibTxStream tx([]() -> uint32_t { return 0x1234abcd; });
        HamlibRxStream rx([]() -> uint32_t { return 0x12345678; }, &tx);
        rx.attach(htonl(INADDR_LOOPBACK));
        rx.source_available(true);
        tx.attach(htonl(INADDR_LOOPBACK));
        tx.sink_available(true);
        HamlibCatReply reply;
        int64_t now = 1000000;
        const auto command = [&](const std::string &line) {
            return hamlib_cat_command(&rig, line.c_str(), reply, &ptt, now, &rx);
        };
        assert(command("+\\stream_caps") == RIG_OK);
        assert(std::strstr(reply.text, "type=AUDIO_RX"));
        assert(std::strstr(reply.text, "type=AUDIO_TX"));
        assert(command("+\\stream_open AUDIO_RX PCM_S16 48000 channels=1") == RIG_OK);
        const auto field = [&](const char *name) {
            const char *value = std::strstr(reply.text, name);
            assert(value);
            return std::strtoul(value + std::strlen(name), nullptr, 10);
        };
        const unsigned rx_id = field("stream_id: ");
        assert(command("+\\stream_open AUDIO_TX PCM_S16 48000 channels=1 require_native=ALL") == -RIG_ENAVAIL);
        assert(command("+\\stream_open AUDIO_TX PCM_S16 48000 channels=1 channels=2") == -RIG_EINVAL);
        unsigned id = 0, port = 0, channels = 1;
        uint32_t token = 0, seq = 0;
        uint64_t timestamp = 0;
        const auto open = [&](unsigned count = 1) {
            assert(command("+\\stream_open AUDIO_TX PCM_S16 48000 channels=" + std::to_string(count)) == RIG_OK);
            channels = count;
            id = field("stream_id: ");
            port = field("udp_port: ");
            token = field("subscribe_token: ");
            seq = 0;
            timestamp = 0;
            assert(id != rx_id && id % 2 == 0);
        };
        open();
        assert(command("+\\stream_status " + std::to_string(rx_id)) == RIG_OK);
        assert(std::strstr(reply.text, "type: AUDIO_RX"));
        const SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        const SOCKET other = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        assert(udp != INVALID_SOCKET && other != INVALID_SOCKET);
        sockaddr_in local = {};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        assert(bind(udp, reinterpret_cast<sockaddr *>(&local), sizeof(local)) == 0);
        assert(bind(other, reinterpret_cast<sockaddr *>(&local), sizeof(local)) == 0);
        DWORD timeout = 1000;
        assert(setsockopt(udp, SOL_SOCKET, SO_RCVTIMEO,
                          reinterpret_cast<const char *>(&timeout), sizeof(timeout)) == 0);
        const auto send = [&](SOCKET from, uint16_t control, uint32_t auth, size_t length = 0) {
            uint8_t wire[RIG_STREAM_HEADER_SIZE + 960];
            rig_stream_packet_header header = {};
            header.version = RIG_STREAM_PROTOCOL_VERSION;
            header.type = RIG_STREAM_TYPE_AUDIO_TX;
            header.stream_id = id;
            header.subscribe_token = auth;
            header.seq = seq;
            header.timestamp = timestamp;
            header.sample_rate = 48000;
            header.format = RIG_STREAM_FMT_ID_PCM_S16;
            header.channels = channels;
            header.control = control;
            header.payload_len = length;
            stream_packet_header_pack(&header, wire);
            for (size_t i = 0; i < length; ++i) {
                wire[RIG_STREAM_HEADER_SIZE + i] = static_cast<uint8_t>(i);
            }
            sockaddr_in address = local;
            address.sin_port = htons(port);
            const int size = RIG_STREAM_HEADER_SIZE + length;
            assert(sendto(from, reinterpret_cast<const char *>(wire), size, 0,
                           reinterpret_cast<sockaddr *>(&address), sizeof(address)) == size);
            tx.poll(now);
        };
        const auto subscribe = [&] {
            send(udp, RIG_STREAM_CTRL_SUBSCRIBE, token);
            for (;;) {
                uint8_t wire[64];
                sockaddr_in from = {};
                int size = sizeof(from);
                const int count = recvfrom(udp, reinterpret_cast<char *>(wire), sizeof(wire),
                                            0, reinterpret_cast<sockaddr *>(&from), &size);
                rig_stream_packet_header header = {};
                assert(count >= RIG_STREAM_HEADER_SIZE);
                assert(stream_packet_header_unpack(wire, count, &header) == 0);
                if (header.stream_id == id && from.sin_port == htons(port)) {
                    assert(header.control == RIG_STREAM_CTRL_SUBSCRIBE_ACK);
                    break;
                }
            }
        };
        HamlibTxStream::Playback packet;
        send(udp, 0, token, 960);
        send(other, RIG_STREAM_CTRL_SUBSCRIBE, token ^ 1);
        assert(!tx.take(packet) && !tx.faulted());
        seq = 1;
        timestamp = 480;
        subscribe();
        send(other, 0, token, 960);
        assert(!tx.take(packet) && !tx.faulted());
        const auto audio = [&] {
            send(udp, 0, token, 960);
            ++seq;
            timestamp += 960 / (channels * 2);
            assert(!tx.faulted());
        };
        for (int i = 0; i < 3; ++i) {
            audio();
        }
        assert(!tx.take(packet)); // Audio alone must never start USB playback or key PTT.
        assert(command("T 3") == RIG_OK && ptt.active());
        assert(tx.take(packet) && packet.length == 1920);
        for (size_t i = 0; i < 960; i += 2) {
            assert(packet.pcm[2 * i] == static_cast<uint8_t>(i));
            assert(packet.pcm[2 * i + 1] == static_cast<uint8_t>(i + 1));
            assert(!std::memcmp(packet.pcm + 2 * i, packet.pcm + 2 * i + 2, 2));
        }
        const uint32_t old_epoch = packet.generation;
        assert(!tx.take(packet)); // Do not drain past an unacknowledged USB write.
        tx.written(old_epoch, 1920, now);
        assert(command("+\\stream_drain " + std::to_string(id)) == -RIG_ETIMEOUT);
        assert(reply.drain_pending);
        while (tx.take(packet)) {
            tx.written(packet.generation, packet.length, now);
        }
        assert(command("+\\stream_drain " + std::to_string(id)) == -RIG_ETIMEOUT);
        now += 70000;
        assert(command("+\\stream_drain " + std::to_string(id)) == RIG_OK);
        assert(!reply.drain_pending);
        assert(command("+\\stream_close " + std::to_string(id)) == RIG_OK);
        assert(!ptt.active() && !ptt.tripped() && !tx.playing(old_epoch));
        assert(rx.active());
        tx.written(old_epoch, 1920, now);
        open(2);
        subscribe();
        assert(command("T 1") == RIG_OK);
        for (int i = 0; i < 7; ++i) {
            audio();
        }
        assert(!tx.take(packet));
        audio();
        assert(tx.take(packet) && packet.length == 960);
        for (size_t i = 0; i < packet.length; ++i) {
            assert(packet.pcm[i] == static_cast<uint8_t>(i));
        }
        assert(command("T 0") == RIG_OK);
        assert(!tx.playing(packet.generation) && !tx.take(packet));
        assert(command("+\\stream_close " + std::to_string(id)) == RIG_OK);
        open();
        subscribe();
        assert(command("T 1") == RIG_OK);
        now += 999999;
        tx.poll(now);
        assert(!tx.faulted());
        ++now;
        tx.poll(now);
        assert(tx.faulted() && tx.prepare_ptt() == -RIG_ENAVAIL);
        assert(command("+\\stream_close " + std::to_string(id)) == RIG_OK);
        assert(!ptt.active() && ptt.tripped());

        open();
        subscribe();
        tx.set_ptt_state(true, now);
        audio();
        now += 499999;
        tx.poll(now);
        assert(!tx.faulted());
        ++now;
        tx.poll(now);
        assert(tx.faulted());
        tx.close();
        tx.set_ptt_state(false, now);
        open();
        subscribe();
        ++seq;
        audio();
        assert(!tx.faulted()); // First sequence need not start at zero.
        ++seq;
        send(udp, 0, token, 960);
        assert(tx.faulted() && !tx.take(packet));
        tx.close();
        open();
        subscribe();
        audio();
        ++timestamp;
        send(udp, 0, token, 960);
        assert(tx.faulted());
        tx.close();
        open();
        subscribe();
        send(udp, 0, token, 959);
        assert(tx.faulted());
        tx.close();
        open();
        subscribe();
        for (int i = 0; i < 64; ++i) {
            audio();
        }
        send(udp, 0, token, 960);
        assert(tx.faulted());
        tx.close();
        open();
        tx.sink_available(false);
        tx.sink_available(true);
        assert(tx.faulted() && tx.prepare_ptt() == -RIG_ENAVAIL);
        HamlibCatPtt idle_guard(true);
        const auto close = "+\\stream_close " + std::to_string(id);
        assert(hamlib_cat_command(&rig, close.c_str(), reply, &idle_guard, now, &rx) == RIG_OK);
        assert(!idle_guard.active() && !idle_guard.tripped());
        open();
        subscribe();
        tx.set_ptt_state(true, now);
        audio();
        assert(command("+\\stream_drain " + std::to_string(id)) == -RIG_ETIMEOUT);
        now += 999999;
        tx.poll(now);
        assert(!tx.faulted());
        assert(command("+\\stream_drain " + std::to_string(id)) == -RIG_ETIMEOUT);
        ++now;
        tx.poll(now);
        assert(tx.faulted()); // Repeated drain requests cannot extend the release grace.
        tx.close();
        open();
        subscribe();
        HamlibCatPtt wspr_guard(true);
        assert(hamlib_cat_command(&rig, "T 3", reply, &wspr_guard, now, &rx) == RIG_OK);
        uint64_t played = 0;
        for (int block = 0; block < 12000; ++block) {
            if (block % 500 == 0) {
                send(udp, RIG_STREAM_CTRL_PING, token);
            }
            audio();
            if (tx.take(packet)) {
                played += packet.length / 4;
                tx.written(packet.generation, packet.length, now);
            }
            now += 10000;
            assert(wspr_guard.poll(&rig, now) == RIG_OK && wspr_guard.active());
        }
        while (tx.take(packet)) {
            played += packet.length / 4;
            tx.written(packet.generation, packet.length, now);
        }
        assert(played == 5760000 && !tx.faulted() && !wspr_guard.tripped());
        assert(command("+\\stream_drain " + std::to_string(id)) == -RIG_ETIMEOUT);
        now += 100000;
        assert(command("+\\stream_drain " + std::to_string(id)) == RIG_OK);
        const auto wspr_close = "+\\stream_close " + std::to_string(id);
        assert(hamlib_cat_command(&rig, wspr_close.c_str(), reply, &wspr_guard, now, &rx) == RIG_OK);
        assert(!wspr_guard.active() && !wspr_guard.tripped());
        assert(closesocket(udp) == 0 && closesocket(other) == 0);
    }
    assert(WSACleanup() == 0);
    std::puts("TX: duplex routing, owner/token/port pinning, mono/stereo, prebuffer, explicit PTT, drain/close, epochs, exact startup/gap deadlines, sequence loss, overflow and USB fault passed");
    std::puts("WSPR-duration simulation: 120 seconds, exactly 5760000 frames, keepalives, active PTT, drained tail and normal RX release passed (deterministic clock, no hardware)");
}
