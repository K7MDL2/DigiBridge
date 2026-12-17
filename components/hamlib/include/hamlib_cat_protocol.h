#pragma once

#include <cstddef>
#include <cstdint>
#include "hamlib/rig.h"

struct HamlibCatReply {
    char text[8192];
    size_t length = 0;
    bool close = false;
    const char *command_name = nullptr;
    bool drain_pending = false;
};

enum class HamlibAudioStop { None, Normal, Fault };

class HamlibCatStreams {
public:
    virtual ~HamlibCatStreams() = default;
    virtual int command(const char *name, char *const *args, int count,
                        bool extended, HamlibCatReply &reply, int64_t now_us) = 0;
    virtual bool transmit_audio_enabled() const { return false; }
    virtual int prepare_ptt() { return RIG_OK; }
    virtual void set_ptt_state(bool, int64_t) {}
    virtual HamlibAudioStop take_stop_request() { return HamlibAudioStop::None; }
};

class HamlibCatPtt {
public:
    explicit HamlibCatPtt(bool enabled = false) : permitted(enabled) {}
    bool enabled() const { return permitted; }
    bool active() const { return release_needed; }
    bool tripped() const { return locked_out; }
    int set(RIG *rig, ptt_t value, int64_t now_us);
    int poll(RIG *rig, int64_t now_us);
    int abort(RIG *rig);

private:
    bool permitted;
    bool release_needed = false;
    bool locked_out = false;
    int64_t deadline_us = 0;
    int release(RIG *rig);
};

int hamlib_cat_command(RIG *rig, const char *line, HamlibCatReply &reply,
                       HamlibCatPtt *ptt = nullptr, int64_t now_us = 0,
                       HamlibCatStreams *streams = nullptr);
