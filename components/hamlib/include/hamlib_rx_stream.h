#pragma once

#include <array>
#include <mutex>
#include "hamlib_cat_protocol.h"

class HamlibRxStream final : public HamlibCatStreams {
public:
    explicit HamlibRxStream(uint32_t (*random_token)(), HamlibCatStreams *transmitter = nullptr)
        : random_token(random_token), transmitter(transmitter) {}
    ~HamlibRxStream() override;
    void attach(uint32_t ipv4);
    void close();
    bool active();
    void source_available(bool ready);
    void push(const uint8_t *pcm, size_t length, int64_t now_us);
    int poll(int64_t now_us);
    int command(const char *name, char *const *args, int count,
                bool extended, HamlibCatReply &reply, int64_t now_us) override;
    bool transmit_audio_enabled() const override { return transmitter != nullptr; }
    int prepare_ptt() override { return transmitter ? transmitter->prepare_ptt() : RIG_OK; }
    void set_ptt_state(bool active, int64_t now_us) override {
        if (transmitter) {
            transmitter->set_ptt_state(active, now_us);
        }
    }
    HamlibAudioStop take_stop_request() override {
        return transmitter ? transmitter->take_stop_request() : HamlibAudioStop::None;
    }

private:
    struct Packet {
        uint64_t timestamp;
        size_t length;
        uint8_t pcm[960];
    };

    std::mutex mutex;
    std::array<Packet, 32> queue = {};
    size_t head = 0;
    size_t queued = 0;
    bool ready = false;
    bool collecting = false;
    bool failed = false;
    uint32_t source_epoch = 0;
    uint32_t opened_epoch = 0;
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
    uint64_t overruns = 0;
    uint64_t sent_packets = 0;
    int64_t opened_at = 0;
    int64_t last_pcm = 0;
    int64_t last_ping = 0;
    int64_t next_error = 0;
    uint32_t (*random_token)();
    HamlibCatStreams *transmitter;

    void close_locked();
    int send_packet(uint16_t control, const uint8_t *payload, size_t length,
                    uint64_t timestamp = 0);
};

HamlibRxStream &hamlib_receive_stream();
