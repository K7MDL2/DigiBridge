#include "hamlib_rx_stream.h"
#include "hamlib_tx_stream.h"
#include "hamlib/rig_state.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <thread>
#include <winsock2.h>
#include <fcntl.h>
#include <io.h>

extern "C" void rig_debug(enum rig_debug_level_e level, const char *format, ...)
{
    if (level > RIG_DEBUG_WARN) {
        return;
    }
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
}

int main(int argc, char **argv)
{
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        std::fprintf(stderr, "Cannot initialize fixture Winsock\n");
        return 1;
    }
    _setmode(_fileno(stdout), _O_BINARY);
    static rig_caps caps = {};
    static rig_state state = {};
    RIG rig = {};
    rig.caps = &caps;
    rig.state_addr = &state;
    caps.rig_model = RIG_MODEL_K3;
    caps.timeout = 1000;
    caps.get_freq = rig_get_freq;
    caps.set_freq = rig_set_freq;
    caps.get_vfo = rig_get_vfo;
    caps.set_vfo = rig_set_vfo;
    state.rx_range_list[0] = {100000, 30000000, RIG_MODE_USB | RIG_MODE_LSB, -1, -1,
                             RIG_VFO_A | RIG_VFO_B, RIG_ANT_1, nullptr};
    state.tuning_steps[0] = {RIG_MODE_USB | RIG_MODE_LSB, 1};
    state.filters[0] = {RIG_MODE_USB | RIG_MODE_LSB, 2400};
    const auto now = [] {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    };
    const bool transmit = argc == 2 && !std::strcmp(argv[1], "--tx");
    const bool slow_cat = argc == 2 && !std::strcmp(argv[1], "--slow-cat");
    HamlibCatPtt ptt(transmit);
    HamlibTxStream tx_stream([]() -> uint32_t { return 0x2345abcd; });
    HamlibRxStream stream([]() -> uint32_t { return 0x1234abcd; }, transmit ? &tx_stream : nullptr);
    stream.attach(htonl(INADDR_LOOPBACK));
    stream.source_available(true);
    tx_stream.attach(htonl(INADDR_LOOPBACK));
    tx_stream.sink_available(true);
    if (argc == 2 && !std::strcmp(argv[1], "--unit")) {
        HamlibCatReply reply;
        const auto command = [&](const char *line, int64_t time) {
            return hamlib_cat_command(&rig, line, reply, nullptr, time, &stream);
        };
        assert(command("+\\stream_open AUDIO_RX PCM_S16 48000 channels=1", 1000000) == RIG_OK);
        assert(stream.poll(1999999) == RIG_OK);
        assert(command("+\\stream_status 1", 1999999) == RIG_OK);
        assert(std::strstr(reply.text, "source_failed: 0\n"));
        assert(stream.poll(2000000) == RIG_OK);
        assert(command("+\\stream_status 1", 2000000) == RIG_OK);
        assert(std::strstr(reply.text, "source_failed: 1\n"));
        assert(stream.poll(30999999) == RIG_OK);
        assert(stream.poll(31000000) == -RIG_ETIMEOUT);
        assert(command("+\\stream_status 1", 31000000) == -RIG_EINVAL);
        assert(command("+\\stream_open AUDIO_RX PCM_S16 48000 channels=1", 32000000) == RIG_OK);
        stream.source_available(false);
        stream.source_available(true);
        assert(stream.poll(32000000) == RIG_OK);
        assert(command("+\\stream_status 2", 32000000) == RIG_OK);
        assert(std::strstr(reply.text, "source_failed: 1\n"));
        stream.close();
        WSACleanup();
        std::puts("RX lifecycle: exact source/subscribe deadlines and source epoch invalidation passed");
        return 0;
    }
    std::atomic<bool> running{true};
    uint64_t tx_frames = 0;
    bool tx_valid = true;
    std::thread producer([&] {
        uint64_t frame = 0;
        HamlibTxStream::Playback packet;
        auto next = std::chrono::steady_clock::now();
        while (running.load()) {
            if (argc == 2 && !std::strcmp(argv[1], "--fail-source") && frame == 48000) {
                stream.source_available(false);
            }
            uint8_t pcm[960];
            for (size_t i = 0; i < 480; ++i, ++frame) {
                const int16_t sample = std::lround(8192 * std::sin(frame * 2 * 3.141592653589793 / 48));
                pcm[2 * i] = sample & 255;
                pcm[2 * i + 1] = static_cast<uint16_t>(sample) >> 8;
            }
            stream.push(pcm, sizeof(pcm), now());
            const int result = stream.poll(now());
            if (result != RIG_OK) {
                std::fprintf(stderr, "Fixture stream poll: %d\n", result);
            }
            if (transmit) {
                tx_stream.poll(now());
                while (tx_stream.take(packet)) {
                    for (size_t i = 0; i < packet.length; i += 4, ++tx_frames) {
                        const uint16_t expected = 0x1000 + tx_frames % 4096;
                        if (packet.pcm[i] != (expected & 255) ||
                            packet.pcm[i + 1] != (expected >> 8) ||
                            std::memcmp(packet.pcm + i, packet.pcm + i + 2, 2)) {
                            tx_valid = false;
                        }
                    }
                    tx_stream.written(packet.generation, packet.length, now());
                }
            }
            next += std::chrono::milliseconds(10);
            std::this_thread::sleep_until(next);
        }
    });
    char line[256];
    HamlibCatReply reply;
    while (std::fgets(line, sizeof(line), stdin)) {
        if (slow_cat && !std::strcmp(line, "+\\get_freq\n")) {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
        }
        hamlib_cat_command(&rig, line, reply, transmit ? &ptt : nullptr, now(), &stream);
        if (std::fwrite(reply.text, 1, reply.length, stdout) != reply.length ||
            std::fflush(stdout) != 0 || reply.close) {
            break;
        }
    }
    running.store(false);
    producer.join();
    stream.close();
    tx_stream.close();
    if (transmit) {
        std::fprintf(stderr, "TX playback: frames=%llu valid=%d\n",
                     static_cast<unsigned long long>(tx_frames), tx_valid);
    }
    if (WSACleanup() != 0) {
        std::fprintf(stderr, "Fixture Winsock cleanup failed\n");
        return 1;
    }
}
