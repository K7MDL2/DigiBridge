#include "hamlib_rx_stream.h"

#include "stream_helpers.h"

using namespace hamlib_audio;

HamlibRxStream::~HamlibRxStream()
{
    close();
}

void HamlibRxStream::close_locked()
{
    close_socket(socket_fd);
    socket_fd = -1;
    collecting = false;
    peer_ip = 0;
    peer_port = 0;
    id = 0;
    head = queued = 0;
}

void HamlibRxStream::close()
{
    const std::lock_guard<std::mutex> lock(mutex);
    close_locked();
}

bool HamlibRxStream::active()
{
    const std::lock_guard<std::mutex> lock(mutex);
    return socket_fd >= 0;
}

void HamlibRxStream::attach(uint32_t ipv4)
{
    const std::lock_guard<std::mutex> lock(mutex);
    close_locked();
    owner_ip = ipv4;
}

void HamlibRxStream::source_available(bool available)
{
    const std::lock_guard<std::mutex> lock(mutex);
    ready = available;
    ++source_epoch;
    head = queued = 0;
}

void HamlibRxStream::push(const uint8_t *pcm, size_t length, int64_t now_us)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if ((!pcm && length) || (length & 1)) {
        warning("Incomplete PCM16 receive sample; source failed");
        ready = false;
        ++source_epoch;
        return;
    }
    if (length) {
        last_pcm = now_us;
    }
    if (!ready || !collecting || failed || !peer_ip) {
        return;
    }
    while (length) {
        const size_t size = length < 960 ? length : 960;
        if (queued == queue.size()) {
            ++overruns;
            if (overruns == 1 || overruns % 100 == 0) {
                warning("RX queue overrun; dropping samples");
            }
        } else {
            auto &packet = queue[(head + queued) % queue.size()];
            packet.timestamp = samples;
            packet.length = size;
            std::memcpy(packet.pcm, pcm, size);
            ++queued;
        }
        samples += size / 2;
        pcm += size;
        length -= size;
    }
}

int HamlibRxStream::send_packet(uint16_t control, const uint8_t *payload,
                                size_t length, uint64_t timestamp)
{
    uint8_t wire[RIG_STREAM_HEADER_SIZE + 960];
    rig_stream_packet_header header = {};
    header.version = RIG_STREAM_PROTOCOL_VERSION;
    header.type = RIG_STREAM_TYPE_AUDIO_RX;
    header.stream_id = id;
    header.subscribe_token = token;
    header.seq = control ? 0 : sequence;
    header.timestamp = timestamp;
    header.sample_rate = 48000;
    header.format = RIG_STREAM_FMT_ID_PCM_S16;
    header.channels = 1;
    header.source_id = 1;
    header.control = control;
    header.payload_len = length;
    stream_packet_header_pack(&header, wire);
    if (length) {
        std::memcpy(wire + RIG_STREAM_HEADER_SIZE, payload, length);
    }
    sockaddr_in peer = {};
    peer.sin_family = AF_INET;
    peer.sin_addr.s_addr = peer_ip;
    peer.sin_port = peer_port;
    const int expected = RIG_STREAM_HEADER_SIZE + length;
    const int count = sendto(socket_fd, reinterpret_cast<const char *>(wire), expected, 0,
                             reinterpret_cast<sockaddr *>(&peer), sizeof(peer));
    if (count == expected) {
        if (!control) {
            ++sent_packets;
            ++sequence;
        }
        return RIG_OK;
    }
    if (count < 0 && would_block()) {
        return -RIG_ETIMEOUT;
    }
    warning("UDP audio send failed");
    return -RIG_EIO;
}

int HamlibRxStream::poll(int64_t now_us)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (socket_fd < 0) {
        return RIG_OK;
    }
    for (int i = 0; i < 4; ++i) {
        uint8_t wire[RIG_STREAM_HEADER_SIZE + 1];
        sockaddr_in peer = {};
        socklen_t size = sizeof(peer);
        const int count = recvfrom(socket_fd, reinterpret_cast<char *>(wire), sizeof(wire),
                                   0, reinterpret_cast<sockaddr *>(&peer), &size);
        if (count < 0) {
#ifdef _WIN32
            if (WSAGetLastError() == WSAEMSGSIZE) {
                warning("Rejected oversized UDP audio control packet");
                continue;
            }
#endif
            if (would_block()) {
                break;
            }
            warning("UDP audio receive failed");
            close_locked();
            return -RIG_EIO;
        }
        rig_stream_packet_header header = {};
        if (count != RIG_STREAM_HEADER_SIZE || peer.sin_family != AF_INET ||
            peer.sin_addr.s_addr != owner_ip ||
            stream_packet_header_unpack(wire, count, &header) != 0 ||
            header.type != RIG_STREAM_TYPE_AUDIO_RX || header.stream_id != id ||
            header.subscribe_token != token || header.payload_len != 0 ||
            (header.control != RIG_STREAM_CTRL_SUBSCRIBE && header.control != RIG_STREAM_CTRL_PING) ||
            (peer_ip && (peer.sin_addr.s_addr != peer_ip || peer.sin_port != peer_port)) ||
            (!peer_ip && header.control != RIG_STREAM_CTRL_SUBSCRIBE)) {
            warning("Rejected invalid UDP audio control packet");
            continue;
        }
        peer_ip = peer.sin_addr.s_addr;
        peer_port = peer.sin_port;
        last_ping = now_us;
        const int result = send_packet(header.control == RIG_STREAM_CTRL_SUBSCRIBE ?
                                      RIG_STREAM_CTRL_SUBSCRIBE_ACK : RIG_STREAM_CTRL_PONG,
                                      nullptr, 0);
        if (result == -RIG_EIO) {
            close_locked();
            return result;
        }
    }
    if (now_us - last_ping >= 30000000) {
        warning("UDP audio subscribe/keepalive timed out; closing RX stream");
        close_locked();
        return -RIG_ETIMEOUT;
    }
    if (!failed && (!ready || source_epoch != opened_epoch ||
                   now_us - (last_pcm > opened_at ? last_pcm : opened_at) >= 1000000)) {
        warning("USB receive audio source failed or stalled");
        failed = true;
        collecting = false;
        head = queued = 0;
    }
    if (failed && peer_ip && now_us >= next_error) {
        uint8_t error[RIG_STREAM_ERROR_WIRE_SIZE];
        stream_error_block_pack(-RIG_EIO, RIG_COMM_REASON_NONE, error);
        next_error = now_us + 1000000;
        const int result = send_packet(RIG_STREAM_CTRL_ERROR, error, sizeof(error));
        if (result == -RIG_EIO) {
            close_locked();
        }
        return result;
    }
    for (int i = 0; peer_ip && queued && i < 8; ++i) {
        const auto &packet = queue[head];
        const int result = send_packet(0, packet.pcm, packet.length, packet.timestamp);
        if (result == -RIG_ETIMEOUT) {
            return RIG_OK;
        }
        if (result != RIG_OK) {
            close_locked();
            return result;
        }
        head = (head + 1) % queue.size();
        --queued;
    }
    return RIG_OK;
}

int HamlibRxStream::command(const char *name, char *const *args, int count,
                            bool extended, HamlibCatReply &reply, int64_t now_us)
{
    const std::lock_guard<std::mutex> lock(mutex);
    char text[1024];
    if (!std::strcmp(name, "stream_caps")) {
        rig_stream_caps caps = {};
        caps.type = RIG_STREAM_TYPE_AUDIO_RX;
        caps.formats = caps.native_formats = RIG_STREAM_FORMAT_PCM_S16;
        caps.sample_rates[0] = caps.native_sample_rates[0] = 48000;
        caps.channels[0] = caps.native_channels[0] = 1;
        caps.max_streams = 1;
        if (stream_caps_format_line(&caps, 1, text, sizeof(text)) < 0) {
            return -RIG_EINTERNAL;
        }
        const int result = append(reply, text);
        if (result != RIG_OK || append(reply, "\n") != RIG_OK) {
            return -RIG_EINTERNAL;
        }
        return transmitter ? transmitter->command(name, args, count, extended, reply, now_us) : RIG_OK;
    }
    if (!std::strcmp(name, "stream_open")) {
        long rate = 0;
        rig_stream_type_t type;
        if (count < 3 || stream_type_parse(args[0], &type) < 0 ||
            !number(args[2], rate)) {
            return -RIG_EINVAL;
        }
        if (type == RIG_STREAM_TYPE_AUDIO_TX && transmitter) {
            return transmitter->command(name, args, count, extended, reply, now_us);
        }
        if (type != RIG_STREAM_TYPE_AUDIO_RX ||
            stream_format_parse(args[1]) != RIG_STREAM_FORMAT_PCM_S16 || rate != 48000) {
            return -RIG_ENAVAIL;
        }
        bool have_channels = false;
        bool have_native = false;
        for (int i = 3; i < count; ++i) {
            if (!std::strncmp(args[i], "channels=", 9) && !have_channels) {
                long channels = 0;
                if (!number(args[i] + 9, channels) || channels != 1) {
                    return -RIG_EINVAL;
                }
                have_channels = true;
            } else if (!std::strncmp(args[i], "require_native=", 15) && !have_native) {
                uint32_t mask = 0;
                if (stream_native_req_parse(args[i] + 15, &mask) < 0) {
                    return -RIG_EINVAL;
                }
                have_native = true;
            } else {
                return -RIG_EINVAL;
            }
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
            warning("Cannot open nonblocking UDP audio socket");
            close_locked();
            return -RIG_EIO;
        }
        udp_port = ntohs(address.sin_port);
        if (++next_id == 0) {
            ++next_id;
        }
        if (transmitter && (next_id % 2 == 0)) {
            ++next_id;
        }
        id = next_id;
        collecting = true;
        failed = false;
        opened_epoch = source_epoch;
        opened_at = last_ping = now_us;
        next_error = 0;
        samples = overruns = sent_packets = 0;
        sequence = 1;
        if (extended) {
            std::snprintf(text, sizeof(text),
                "stream_id: %u\nsource_id: 1\nudp_port: %u\nsubscribe_token: %lu\n"
                "max_payload: 960\nconversions: NONE\n",
                id, udp_port, static_cast<unsigned long>(token));
        } else {
            std::snprintf(text, sizeof(text), "%u\n1\n%u\n%lu\n960\n",
                          id, udp_port, static_cast<unsigned long>(token));
        }
        return append(reply, text);
    }
    long requested = 0;
    if (count == 1 && number(args[0], requested) && transmitter && requested > 0 &&
        requested <= 65535 && requested % 2 == 0) {
        return transmitter->command(name, args, count, extended, reply, now_us);
    }
    if (count != 1 || !number(args[0], requested) || requested != id || socket_fd < 0) {
        return -RIG_EINVAL;
    }
    if (!std::strcmp(name, "stream_close")) {
        close_locked();
        return RIG_OK;
    }
    if (!std::strcmp(name, "stream_status")) {
        if (!extended) {
            return -RIG_ENIMPL;
        }
        std::snprintf(text, sizeof(text),
            "type: AUDIO_RX\nstream_id: %u\nsample_rate: 48000\nformat: PCM_S16\n"
            "channels: 1\nudp_port: %u\npaused: 0\nmuted: 0\nconversions: NONE\n"
            "packet_count: %llu\noverruns: %llu\nfail_reason: NONE\nsource_failed: %d\n",
            id, udp_port, static_cast<unsigned long long>(sent_packets),
            static_cast<unsigned long long>(overruns), failed);
        return append(reply, text);
    }
    return -RIG_ENIMPL;
}
