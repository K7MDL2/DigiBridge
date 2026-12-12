#pragma once

#include <cstdint>
#include "hamlib_cat_protocol.h"

class HamlibCatServer {
public:
    HamlibCatServer();
    bool prepare(RIG *rig);
    void poll(RIG *rig, bool network_up, uint32_t network_epoch);
    void stop(RIG *rig);

private:
    int listener = -1;
    int client = -1;
    char input[256] = {};
    size_t input_size = 0;
    HamlibCatReply reply = {};
    size_t sent = 0;
    int64_t last_activity = 0;
    int64_t pending_since = 0;
    int64_t retry_at = 0;
    uint32_t epoch = 0;
    HamlibCatPtt ptt;
    int64_t ptt_retry_at = 0;

    void close_client(RIG *rig);
};
