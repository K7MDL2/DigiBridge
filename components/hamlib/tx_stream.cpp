#include "hamlib_tx_stream.h"
#include "stream_helpers.h"
#include <algorithm>

using namespace hamlib_audio;

HamlibTxStream::~HamlibTxStream()
{
    close();
}

void HamlibTxStream::reset_playback()
{
    ++generation;
    head = queued = queued_frames = 0;
    started = pending = received = false;
    play_until = 0;
}

void HamlibTxStream::close_locked()
{
    close_socket(socket_fd);
    socket_fd = -1;
    id = peer_port = 0;
    peer_ip = 0;
    reset_playback();
}

void HamlibTxStream::close()
{
    const std::lock_guard<std::mutex> lock(mutex);
    close_locked();
}

void HamlibTxStream::attach(uint32_t ipv4)
{
    const std::lock_guard<std::mutex> lock(mutex);
    close_locked();
    owner_ip = ipv4;
    stop_requested = HamlibAudioStop::None;
}

bool HamlibTxStream::active()
{
    const std::lock_guard<std::mutex> lock(mutex);
    return socket_fd >= 0;
}

void HamlibTxStream::fail(const char *message)
{
    if (!failed) {
        warning(message);
        failed = true;
        reset_playback();
    }
}

void HamlibTxStream::sink_available(bool available)
{
    const std::lock_guard<std::mutex> lock(mutex);
    ready = available;
    if (!available && socket_fd >= 0) {
        fail("USB transmit audio output failed/disconnected");
    }
}

void HamlibTxStream::set_ptt_state(bool active, int64_t now_us)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (active == keyed) {
        return;
    }
    keyed = active;
    if (keyed) {
        keyed_at = now_us;
        received = queued != 0;
    } else {
        reset_playback();
    }
}

bool HamlibTxStream::faulted()
{
    const std::lock_guard<std::mutex> lock(mutex);
    return socket_fd >= 0 && failed;
}

int HamlibTxStream::prepare_ptt()
{
    const std::lock_guard<std::mutex> lock(mutex);
    return socket_fd >= 0 && (failed || !ready) ? -RIG_ENAVAIL : RIG_OK;
}

HamlibAudioStop HamlibTxStream::take_stop_request()
{
    const std::lock_guard<std::mutex> lock(mutex);
    const auto requested = stop_requested;
    stop_requested = HamlibAudioStop::None;
    return requested;
}

int HamlibTxStream::send_control(uint16_t control)
{
    uint8_t wire[RIG_STREAM_HEADER_SIZE + RIG_STREAM_ERROR_WIRE_SIZE];
    rig_stream_packet_header header = {};
    header.version = RIG_STREAM_PROTOCOL_VERSION;
    header.type = RIG_STREAM_TYPE_AUDIO_TX;
    header.stream_id = id;
    header.subscribe_token = token;
    header.sample_rate = 48000;
    header.format = RIG_STREAM_FMT_ID_PCM_S16;
    header.channels = channels;
    header.source_id = 2;
    header.control = control;
    if (control == RIG_STREAM_CTRL_ERROR) {
        header.payload_len = RIG_STREAM_ERROR_WIRE_SIZE;
        stream_error_block_pack(-RIG_EIO, RIG_COMM_REASON_NONE, wire + RIG_STREAM_HEADER_SIZE);
    }
    stream_packet_header_pack(&header, wire);
    sockaddr_in peer = {};
    peer.sin_family = AF_INET;
    peer.sin_addr.s_addr = peer_ip;
    peer.sin_port = peer_port;
    const int length = RIG_STREAM_HEADER_SIZE + header.payload_len;
    const int sent = sendto(socket_fd, reinterpret_cast<const char *>(wire), length, 0,
                            reinterpret_cast<sockaddr *>(&peer), sizeof(peer));
    if (sent == length) {
        return RIG_OK;
    }
    return sent < 0 && would_block() ? -RIG_ETIMEOUT : -RIG_EIO;
}

void HamlibTxStream::poll(int64_t now_us)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (socket_fd < 0) {
        return;
    }
    for (int i = 0; i < 8; ++i) {
        uint8_t wire[RIG_STREAM_HEADER_SIZE + 961];
        sockaddr_in peer = {};
        socklen_t size = sizeof(peer);
        const int count = recvfrom(socket_fd, reinterpret_cast<char *>(wire), sizeof(wire),
                                   0, reinterpret_cast<sockaddr *>(&peer), &size);
        if (count < 0) {
#ifdef _WIN32
            if (WSAGetLastError() == WSAEMSGSIZE) {
                warning("Rejected oversized TX audio datagram");
                continue;
            }
#endif
            if (would_block()) {
                break;
            }
            fail("UDP transmit audio receive failed");
            break;
        }
        rig_stream_packet_header header = {};
        if (count < RIG_STREAM_HEADER_SIZE || peer.sin_family != AF_INET ||
            peer.sin_addr.s_addr != owner_ip ||
            stream_packet_header_unpack(wire, count, &header) != 0 ||
            header.type != RIG_STREAM_TYPE_AUDIO_TX || header.stream_id != id ||
            header.subscribe_token != token ||
            (peer_ip && (peer.sin_addr.s_addr != peer_ip || peer.sin_port != peer_port))) {
            warning("Rejected unowned/invalid TX audio datagram");
            continue;
        }
        if (count == RIG_STREAM_HEADER_SIZE && !header.payload_len &&
            (header.control == RIG_STREAM_CTRL_SUBSCRIBE || header.control == RIG_STREAM_CTRL_PING)) {
            peer_ip = peer.sin_addr.s_addr;
            peer_port = peer.sin_port;
            last_ping = now_us;
            if (send_control(header.control == RIG_STREAM_CTRL_SUBSCRIBE ?
                             RIG_STREAM_CTRL_SUBSCRIBE_ACK : RIG_STREAM_CTRL_PONG) == -RIG_EIO) {
                fail("UDP transmit audio control send failed");
            }
            continue;
        }
        if (failed) {
            continue;
        }
        if (header.control || header.payload_len == 0 || header.payload_len > 960 ||
            count != RIG_STREAM_HEADER_SIZE + header.payload_len ||
            header.sample_rate != 48000 || header.format != RIG_STREAM_FMT_ID_PCM_S16 ||
            header.channels != channels || header.payload_len % (channels * 2) ||
            (sequenced && (header.seq != sequence || header.timestamp != samples))) {
            fail("TX audio geometry/sequence/timestamp error; dropping queued audio");
            break;
        }
        if (queued == queue.size()) {
            fail("TX audio queue overflow; dropping queued audio");
            break;
        }
        // Upstream NET TX starts with data, not the RX SUBSCRIBE handshake.
        peer_ip = peer.sin_addr.s_addr;
        peer_port = peer.sin_port;
        auto &packet = queue[(head + queued) % queue.size()];
        packet.length = header.payload_len;
        std::memcpy(packet.pcm, wire + RIG_STREAM_HEADER_SIZE, packet.length);
        ++queued;
        const size_t frames = packet.length / (channels * 2);
        queued_frames += frames;
        sequence = header.seq + 1;
        samples = header.timestamp + frames;
        sequenced = true;
        ++packet_count;
        last_pcm = now_us;
        if (keyed) {
            received = true;
        }
    }
    if (now_us - last_ping >= 30000000) {
        fail("TX audio subscribe/keepalive timed out");
    }
    if (keyed && !failed) {
        if (draining ? now_us - drain_at >= 1000000 :
            now_us - std::max(keyed_at, last_pcm) >= (received ? 500000 : 1000000)) {
            fail("TX audio startup/starvation/drain deadline exceeded");
        }
    }
    if (failed && peer_ip && now_us >= next_error) {
        next_error = now_us + 1000000;
        if (send_control(RIG_STREAM_CTRL_ERROR) == -RIG_EIO) {
            warning("Cannot send TX audio source-error notification");
        }
    }
}

bool HamlibTxStream::playing(uint32_t epoch)
{
    const std::lock_guard<std::mutex> lock(mutex);
    return socket_fd >= 0 && ready && !failed && keyed && epoch == generation;
}

bool HamlibTxStream::take(Playback &output)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (socket_fd < 0 || !ready || failed || !keyed || !queued || pending ||
        (!started && queued_frames < 1920 && !draining)) {
        return false;
    }
    const auto &packet = queue[head];
    output.generation = generation;
    if (channels == 1) {
        for (size_t i = 0; i < packet.length; i += 2) {
            std::memcpy(output.pcm + i * 2, packet.pcm + i, 2);
            std::memcpy(output.pcm + i * 2 + 2, packet.pcm + i, 2);
        }
        output.length = packet.length * 2;
    } else {
        std::memcpy(output.pcm, packet.pcm, packet.length);
        output.length = packet.length;
    }
    queued_frames -= packet.length / (channels * 2);
    head = (head + 1) % queue.size();
    --queued;
    pending = started = true;
    return true;
}

void HamlibTxStream::written(uint32_t epoch, size_t length, int64_t now_us)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (epoch == generation) {
        pending = false;
        play_until = std::max(play_until, now_us) + static_cast<int64_t>(length / 4) * 1000000 / 48000;
    }
}

int HamlibTxStream::command(const char *name, char *const *args, int count,
                            bool extended, HamlibCatReply &reply, int64_t now_us)
{
    const std::lock_guard<std::mutex> lock(mutex);
    char text[1024];
    if (!std::strcmp(name, "stream_caps")) {
        rig_stream_caps caps = {};
        caps.type = RIG_STREAM_TYPE_AUDIO_TX;
        caps.formats = caps.native_formats = RIG_STREAM_FORMAT_PCM_S16;
        caps.sample_rates[0] = caps.native_sample_rates[0] = 48000;
        caps.channels[0] = 1;
        caps.channels[1] = caps.native_channels[0] = 2;
        caps.max_streams = 1;
        if (stream_caps_format_line(&caps, 1, text, sizeof(text)) < 0) {
            return -RIG_EINTERNAL;
        }
        const int result = append(reply, text);
        return result == RIG_OK ? append(reply, "\n") : result;
    }
    if (!std::strcmp(name, "stream_open")) {
        rig_stream_type_t type;
        long rate = 0;
        if (count < 3 || stream_type_parse(args[0], &type) < 0 || !number(args[2], rate)) {
            return -RIG_EINVAL;
        }
        if (type != RIG_STREAM_TYPE_AUDIO_TX || rate != 48000 ||
            stream_format_parse(args[1]) != RIG_STREAM_FORMAT_PCM_S16) {
            return -RIG_ENAVAIL;
        }
        bool have_channels = false;
        bool have_native = false;
        long requested_channels = 1;
        uint32_t native = 0;
        for (int i = 3; i < count; ++i) {
            if (!std::strncmp(args[i], "channels=", 9) && !have_channels) {
                if (!number(args[i] + 9, requested_channels) ||
                    (requested_channels != 1 && requested_channels != 2)) {
                    return -RIG_EINVAL;
                }
                have_channels = true;
            } else if (!std::strncmp(args[i], "require_native=", 15) && !have_native) {
                if (stream_native_req_parse(args[i] + 15, &native) < 0) {
                    return -RIG_EINVAL;
                }
                have_native = true;
            } else {
                return -RIG_EINVAL;
            }
        }
        if (requested_channels == 1 && (native & RIG_STREAM_CONV_CHANNELS)) {
            return -RIG_ENAVAIL;
        }
        if (socket_fd >= 0 || !ready || !owner_ip) {
            return -RIG_ENAVAIL;
        }
        token = random_token();
        if (!token) {
            return -RIG_EINTERNAL;
        }
        socket_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        socklen_t size = sizeof(address);
        if (socket_fd < 0 || !nonblocking(socket_fd) ||
            bind(socket_fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
            getsockname(socket_fd, reinterpret_cast<sockaddr *>(&address), &size) != 0) {
            close_locked();
            warning("Cannot open nonblocking TX audio socket");
            return -RIG_EIO;
        }
        udp_port = ntohs(address.sin_port);
        next_id = static_cast<uint16_t>(next_id + 2);
        if (!next_id) {
            next_id = 2;
        }
        id = next_id;
        channels = static_cast<unsigned>(requested_channels);
        failed = sequenced = draining = false;
        reset_playback();
        keyed_at = last_ping = now_us;
        last_pcm = next_error = drain_at = 0;
        packet_count = 0;
        if (extended) {
            std::snprintf(text, sizeof(text),
                "stream_id: %u\nsource_id: 2\nudp_port: %u\nsubscribe_token: %lu\n"
                "max_payload: 960\nconversions: %s\n",
                id, udp_port, static_cast<unsigned long>(token), channels == 1 ? "CHANNELS" : "NONE");
        } else {
            std::snprintf(text, sizeof(text), "%u\n2\n%u\n%lu\n960\n",
                          id, udp_port, static_cast<unsigned long>(token));
        }
        return append(reply, text);
    }
    long requested = 0;
    if (count != 1 || !number(args[0], requested) || requested != id || socket_fd < 0) {
        return -RIG_EINVAL;
    }
    if (!std::strcmp(name, "stream_close")) {
        stop_requested = failed ? HamlibAudioStop::Fault : HamlibAudioStop::Normal;
        close_locked();
        return RIG_OK;
    }
    if (!std::strcmp(name, "stream_drain")) {
        if (failed) {
            return -RIG_EIO;
        }
        if (!draining) {
            draining = true;
            drain_at = now_us;
        }
        reply.drain_pending = queued || pending || now_us < play_until + 20000 ||
                              now_us - last_pcm < 20000;
        return reply.drain_pending ? -RIG_ETIMEOUT : RIG_OK;
    }
    if (!std::strcmp(name, "stream_status")) {
        if (!extended) {
            return -RIG_ENIMPL;
        }
        std::snprintf(text, sizeof(text),
            "type: AUDIO_TX\nstream_id: %u\nsample_rate: 48000\nformat: PCM_S16\n"
            "channels: %u\nudp_port: %u\npaused: 0\nmuted: 0\nconversions: %s\n"
            "packet_count: %llu\noverruns: 0\nfail_reason: NONE\nsource_failed: %d\n",
            id, channels, udp_port, channels == 1 ? "CHANNELS" : "NONE",
            static_cast<unsigned long long>(packet_count), failed);
        return append(reply, text);
    }
    return -RIG_ENIMPL;
}
