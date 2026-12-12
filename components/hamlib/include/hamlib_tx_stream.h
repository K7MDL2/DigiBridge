#pragma once

#include <array>
#include <mutex>
#include "hamlib_cat_protocol.h"

class HamlibTxStream final : public HamlibCatStreams {
public:
    struct Playback {
        uint32_t generation;
        size_t length;
        uint8_t pcm[1920];
    };

    explicit HamlibTxStream(uint32_t (*random_token)()) : random_token(random_token) {}
    ~HamlibTxStream() override;
    void attach(uint32_t ipv4);
    void close();
    bool active();
    void sink_available(bool available);
    void set_ptt_state(bool active, int64_t now_us) override;
    bool faulted();
    void poll(int64_t now_us);
    bool take(Playback &packet);
    bool playing(uint32_t generation);
    void written(uint32_t generation, size_t length, int64_t now_us);
    int command(const char *name, char *const *args, int count,
                bool extended, HamlibCatReply &reply, int64_t now_us) override;
    int prepare_ptt() override;
    HamlibAudioStop take_stop_request() override;

private:
    struct Packet {
        size_t length;
        uint8_t pcm[960];
    };
    std::mutex mutex;
    std::array<Packet, 64> queue = {};
    size_t head = 0;
    size_t queued = 0;
    size_t queued_frames = 0;
    bool ready = false;
    bool failed = false;
    bool keyed = false;
    bool received = false;
    bool started = false;
    bool pending = false;
    bool sequenced = false;
    bool draining = false;
    HamlibAudioStop stop_requested = HamlibAudioStop::None;
    unsigned channels = 1;
    uint32_t generation = 0;
    uint32_t owner_ip = 0;
    uint32_t peer_ip = 0;
    uint16_t peer_port = 0;
    uint16_t next_id = 0;
    uint16_t id = 0;
    intptr_t socket_fd = -1;
    uint16_t udp_port = 0;
    uint32_t token = 0;
    uint32_t sequence = 0;
    uint64_t samples = 0;
    uint64_t packet_count = 0;
    int64_t keyed_at = 0;
    int64_t last_pcm = 0;
    int64_t last_ping = 0;
    int64_t next_error = 0;
    int64_t drain_at = 0;
    int64_t play_until = 0;
    uint32_t (*random_token)();

    void reset_playback();
    void close_locked();
    void fail(const char *message);
    int send_control(uint16_t control);
};

HamlibTxStream &hamlib_transmit_stream();
