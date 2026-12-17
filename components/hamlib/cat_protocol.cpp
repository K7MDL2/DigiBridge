#include "hamlib_cat_protocol.h"

#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hamlib/rig_state.h"

namespace {
class Output {
public:
    HamlibCatReply &reply;
    bool failed = false;

    void add(const char *format, ...)
    {
        if (failed) {
            return;
        }
        va_list args;
        va_start(args, format);
        const int count = vsnprintf(reply.text + reply.length,
                                    sizeof(reply.text) - reply.length, format, args);
        va_end(args);
        if (count < 0 || size_t(count) >= sizeof(reply.text) - reply.length) {
            failed = true;
            return;
        }
        reply.length += size_t(count);
    }
};

struct Command {
    const char *name;
    const char *alias;
    int arguments;
    bool getter;
};
constexpr Command commands[] = {
    {"chk_vfo", "", 0, true}, {"dump_state", "", 0, true},
    {"get_freq", "f", 0, true}, {"set_freq", "F", 1, false},
    {"get_mode", "m", 0, true}, {"set_mode", "M", 2, false},
    {"get_vfo", "v", 0, true}, {"set_vfo", "V", 1, false},
    {"get_split_vfo", "s", 0, true}, {"set_split_vfo", "S", 2, false},
    {"get_split_freq", "i", 0, true}, {"set_split_freq", "I", 1, false},
    {"get_split_mode", "x", 0, true}, {"set_split_mode", "X", 2, false},
    {"get_split_freq_mode", "k", 0, true}, {"set_split_freq_mode", "K", 3, false},
    {"get_ptt", "t", 0, true}, {"set_ptt", "T", 1, false},
    {"get_level", "l", 1, true},
    {"get_info", "_", 0, true}, {"get_powerstat", "", 0, true},
    {"get_lock_mode", "", 0, false},
    {"stream_caps", "", 0, false},
    {"stream_open", "", -1, false}, {"stream_close", "", 1, false},
    {"stream_status", "", 1, false},
    {"stream_drain", "", 1, false},
};
constexpr setting_t meter_levels = RIG_LEVEL_SWR | RIG_LEVEL_RFPOWER_METER_WATTS;

setting_t available_meters(const RIG *rig)
{
    return rig->caps->get_level ? rig->state_addr->has_get_level & meter_levels : 0;
}

bool integer(const char *text, long &value)
{
    char *end;
    errno = 0;
    value = strtol(text, &end, 10);
    return text[0] && !*end && errno == 0;
}

bool parse_frequency(const char *text, freq_t &value)
{
    char *end;
    errno = 0;
    value = strtod(text, &end);
    return text[0] && !*end && !errno && std::isfinite(value) && value > 0;
}

bool parse_mode_width(const char *text, const char *passband, rmode_t &mode,
                      pbwidth_t &width, bool allow_none)
{
    mode = rig_parse_mode(text);
    return (mode != RIG_MODE_NONE || (allow_none && !strcmp(text, "None"))) &&
           integer(passband, width) && width >= RIG_PASSBAND_NOCHANGE;
}

void dump_state(RIG *rig, Output &out, bool ptt_enabled)
{
    const auto &state = *rig->state_addr;
    const auto &caps = *rig->caps;
    out.add("1\n%lu\n0\n", static_cast<unsigned long>(caps.rig_model));
    for (const auto &range : state.rx_range_list) {
        if (RIG_IS_FRNG_END(range)) {
            break;
        }
        out.add("%.0f %.0f 0x%llx %d %d 0x%x 0x%x\n", range.startf, range.endf,
                static_cast<unsigned long long>(range.modes), range.low_power,
                range.high_power, unsigned(range.vfo), unsigned(range.ant));
    }
    // No TX ranges or optional functions are exposed by this CAT-only server.
    out.add("0 0 0 0 0 0 0\n0 0 0 0 0 0 0\n");
    for (const auto &step : state.tuning_steps) {
        if (RIG_IS_TS_END(step)) {
            break;
        }
        out.add("0x%llx %ld\n", static_cast<unsigned long long>(step.modes), long(step.ts));
    }
    out.add("0 0\n");
    for (const auto &filter : state.filters) {
        if (RIG_IS_FLT_END(filter)) {
            break;
        }
        out.add("0x%llx %ld\n", static_cast<unsigned long long>(filter.modes), long(filter.width));
    }
    out.add("0 0\n0\n0\n0\n0\n\n\n0x0\n0x0\n0x%llx\n0x0\n0x0\n0x0\n",
            static_cast<unsigned long long>(available_meters(rig)));
    out.add("vfo_ops=0x0\nptt_type=0x%x\ntargetable_vfo=0x0\n",
            unsigned(ptt_enabled ? RIG_PTT_RIG : RIG_PTT_NONE));
    out.add("has_set_vfo=%d\nhas_get_vfo=%d\nhas_set_freq=%d\nhas_get_freq=%d\n",
            caps.set_vfo != nullptr, caps.get_vfo != nullptr,
            caps.set_freq != nullptr, caps.get_freq != nullptr);
    out.add("has_set_conf=0\nhas_get_conf=0\nhas_get_ant=0\nhas_set_ant=0\n"
            "has_power2mW=0\nhas_mW2power=0\ntimeout=%d\nrig_model=%lu\n"
            "rigctld_version=DigiBridge-CAT-only\nhamlib_version=%s\ndone\n",
            caps.timeout, static_cast<unsigned long>(caps.rig_model), hamlib_version);
}

int execute(RIG *rig, const Command &command, char *const *args, bool extended, Output &out,
            HamlibCatPtt *ptt_control, int64_t now_us, HamlibCatStreams *streams, int count)
{
    const char *name = command.name;
    if (!strncmp(name, "stream_", 7) && streams) {
        int result = streams->command(name, args, count, extended, out.reply, now_us);
        const auto stop = streams->take_stop_request();
        if (stop != HamlibAudioStop::None && ptt_control) {
            streams->set_ptt_state(false, now_us);
            const int released = stop == HamlibAudioStop::Fault && ptt_control->active() ? ptt_control->abort(rig) :
                ptt_control->set(rig, RIG_PTT_OFF, now_us);
            if (released != RIG_OK) {
                out.reply.drain_pending = false;
                result = released;
            }
        }
        return result;
    }
    if (!strcmp(name, "chk_vfo")) {
        out.add("0\n");
        return RIG_OK;
    }
    if (!strcmp(name, "get_info")) {
        out.add("%sDigiBridge Hamlib K3; %s; %s\n", extended ? "Info: " : "",
                ptt_control && ptt_control->tripped() ? "PTT LOCKED until reboot" :
                ptt_control && ptt_control->enabled() ? "bench PTT, 180s limit" : "TX disabled",
                streams ? (streams->transmit_audio_enabled() ? "native RX/TX audio" :
                           "native RX audio; TX audio disabled") : "audio disabled");
        return RIG_OK;
    }
    if (!strcmp(name, "stream_caps")) {
        return RIG_OK;
    }
    if (!strcmp(name, "set_ptt")) {
        long ptt;
        if (!integer(args[0], ptt) || ptt < 0 || ptt > 3) {
            return -RIG_EINVAL;
        }
        if (ptt_control) {
            if (ptt != 0 && streams) {
                const int result = streams->prepare_ptt();
                if (result != RIG_OK) {
                    return result;
                }
            }
            const int result = ptt_control->set(rig, static_cast<ptt_t>(ptt), now_us);
            if (streams) {
                streams->set_ptt_state(ptt_control->active() && !ptt_control->tripped(), now_us);
            }
            return result;
        }
        if (ptt != 0) {
            return -RIG_ENAVAIL;
        }
        if (!rig || !rig->state_addr || !rig->caps) {
            return -RIG_EIO;
        }
        return rig_set_ptt(rig, RIG_VFO_CURR, RIG_PTT_OFF);
    }
    if (!rig || !rig->state_addr || !rig->caps) {
        return -RIG_EIO;
    }
    if (ptt_control && ptt_control->active() && !strncmp(name, "set_", 4)) {
        return -RIG_ERJCTED;
    }
    if (!strcmp(name, "dump_state")) {
        dump_state(rig, out, ptt_control && ptt_control->enabled());
        return RIG_OK;
    }
    if (!strcmp(name, "get_level")) {
        setting_t level = 0;
        if (!strcmp(args[0], "SWR")) {
            level = RIG_LEVEL_SWR;
        } else if (!strcmp(args[0], "RFPOWER_METER_WATTS")) {
            level = RIG_LEVEL_RFPOWER_METER_WATTS;
        }
        if (!(available_meters(rig) & level)) {
            return -RIG_ENAVAIL;
        }
        value_t value = {};
        const int result = rig_get_level(rig, RIG_VFO_CURR, level, &value);
        if (result == RIG_OK) {
            if (!std::isfinite(value.f) || value.f < 0) {
                return -RIG_EPROTO;
            }
            out.add("%s%g\n", extended ? "Level Value: " : "", double(value.f));
        }
        return result;
    }
    if (!strcmp(name, "get_freq") || !strcmp(name, "get_split_freq")) {
        const bool split = !strcmp(name, "get_split_freq");
        freq_t frequency = 0;
        int result;
        if (split) {
            result = rig_get_split_freq(rig, RIG_VFO_TX, &frequency);
        } else {
            // Front-panel tuning must not be hidden by a recent diagnostic/client poll.
            const int previous_timeout = rig_get_cache_timeout_ms(rig, HAMLIB_CACHE_ALL);
            if (previous_timeout < 0) {
                return -RIG_EIO;
            }
            result = rig_set_cache_timeout_ms(rig, HAMLIB_CACHE_ALL, 0);
            if (result != RIG_OK) {
                return result;
            }
            result = rig_get_freq(rig, RIG_VFO_CURR, &frequency);
            const int restored = rig_set_cache_timeout_ms(rig, HAMLIB_CACHE_ALL, previous_timeout);
            if (result == RIG_OK && restored != RIG_OK) {
                result = restored;
            }
        }
        if (result == RIG_OK) {
            out.add("%s%.0f\n", extended ? (split ? "TX Frequency: " : "Frequency: ") : "",
                    frequency);
        }
        return result;
    }
    if (!strcmp(name, "set_freq") || !strcmp(name, "set_split_freq")) {
        freq_t frequency;
        if (!parse_frequency(args[0], frequency)) {
            return -RIG_EINVAL;
        }
        return !strcmp(name, "set_split_freq") ?
               rig_set_split_freq(rig, RIG_VFO_TX, frequency) :
               rig_set_freq(rig, RIG_VFO_CURR, frequency);
    }
    if (!strcmp(name, "get_mode") || !strcmp(name, "get_split_mode")) {
        const bool split = !strcmp(name, "get_split_mode");
        rmode_t mode = RIG_MODE_NONE;
        pbwidth_t width = 0;
        const int result = split ? rig_get_split_mode(rig, RIG_VFO_TX, &mode, &width) :
                           rig_get_mode(rig, RIG_VFO_CURR, &mode, &width);
        if (result == RIG_OK) {
            out.add("%s%s\n%s%ld\n",
                    extended ? (split ? "TX Mode: " : "Mode: ") : "", rig_strrmode(mode),
                    extended ? (split ? "TX Passband: " : "Passband: ") : "", long(width));
        }
        return result;
    }
    if (!strcmp(name, "set_mode") || !strcmp(name, "set_split_mode")) {
        const bool split = !strcmp(name, "set_split_mode");
        rmode_t mode;
        pbwidth_t width;
        if (!parse_mode_width(args[0], args[1], mode, width, split)) {
            return -RIG_EINVAL;
        }
        return split ? rig_set_split_mode(rig, RIG_VFO_TX, mode, width) :
               rig_set_mode(rig, RIG_VFO_CURR, mode, width);
    }
    if (!strcmp(name, "set_split_freq_mode")) {
        freq_t frequency;
        rmode_t mode;
        pbwidth_t width;
        if (!parse_frequency(args[0], frequency) ||
            !parse_mode_width(args[1], args[2], mode, width, true)) {
            return -RIG_EINVAL;
        }
        return rig_set_split_freq_mode(rig, RIG_VFO_TX, frequency, mode, width);
    }
    if (!strcmp(name, "get_split_freq_mode")) {
        freq_t frequency = 0;
        rmode_t mode = RIG_MODE_NONE;
        pbwidth_t width = 0;
        const int result = rig_get_split_freq_mode(rig, RIG_VFO_TX, &frequency, &mode, &width);
        if (result == RIG_OK) {
            out.add("%s%.0f\n%s%s\n%s%ld\n",
                    extended ? "TX Frequency: " : "", frequency,
                    extended ? "TX Mode: " : "", rig_strrmode(mode),
                    extended ? "TX Passband: " : "", long(width));
        }
        return result;
    }
    if (!strcmp(name, "get_vfo")) {
        vfo_t vfo = RIG_VFO_NONE;
        const int result = rig_get_vfo(rig, &vfo);
        if (result == RIG_OK) {
            out.add("%s%s\n", extended ? "VFO: " : "", rig_strvfo(vfo));
        }
        return result;
    }
    if (!strcmp(name, "set_vfo")) {
        const vfo_t vfo = rig_parse_vfo(args[0]);
        if (vfo != RIG_VFO_A && vfo != RIG_VFO_B) {
            return -RIG_EINVAL;
        }
        return rig_set_vfo(rig, vfo);
    }
    if (!strcmp(name, "get_split_vfo")) {
        split_t split = RIG_SPLIT_OFF;
        vfo_t tx_vfo = RIG_VFO_NONE;
        const int result = rig_get_split_vfo(rig, RIG_VFO_CURR, &split, &tx_vfo);
        if (result == RIG_OK) {
            out.add("%s%d\n%s%s\n", extended ? "Split: " : "", int(split),
                    extended ? "TX VFO: " : "", rig_strvfo(tx_vfo));
        }
        return result;
    }
    if (!strcmp(name, "set_split_vfo")) {
        long split;
        const vfo_t vfo = rig_parse_vfo(args[1]);
        if (!integer(args[0], split) || (split != 0 && split != 1) ||
            (vfo != RIG_VFO_A && vfo != RIG_VFO_B)) {
            return -RIG_EINVAL;
        }
        return rig_set_split_vfo(rig, RIG_VFO_CURR,
                                 split ? RIG_SPLIT_ON : RIG_SPLIT_OFF, vfo);
    }
    if (!strcmp(name, "get_ptt")) {
        ptt_t ptt = RIG_PTT_OFF;
        const int result = rig_get_ptt(rig, RIG_VFO_CURR, &ptt);
        if (result == RIG_OK) {
            out.add("%s%d\n", extended ? "PTT: " : "", int(ptt));
        }
        return result;
    }
    if (!strcmp(name, "get_lock_mode")) {
        int locked = 0;
        const int result = rig_get_lock_mode(rig, &locked);
        if (result == RIG_OK) {
            out.add("%s%d\n", extended ? "Locked: " : "", locked);
        }
        return result;
    }
    powerstat_t power = RIG_POWER_OFF;
    const int result = rig_get_powerstat(rig, &power);
    if (result == RIG_OK) {
        out.add("%s%d\n", extended ? "Power Status: " : "", int(power));
    }
    return result;
}

int checked_ptt(RIG *rig, ptt_t requested)
{
    if (!rig || !rig->caps || !rig->state_addr) {
        return -RIG_EIO;
    }
    int result = rig_set_ptt(rig, RIG_VFO_CURR, requested);
    if (result != RIG_OK) {
        return result;
    }
    // The setter updates Hamlib's cache even when a backend's readback fails.
    const int previous_timeout = rig_get_cache_timeout_ms(rig, HAMLIB_CACHE_PTT);
    if (previous_timeout < 0) {
        return -RIG_EIO;
    }
    result = rig_set_cache_timeout_ms(rig, HAMLIB_CACHE_PTT, 0);
    if (result != RIG_OK) {
        return result;
    }
    ptt_t actual = RIG_PTT_OFF;
    result = rig_get_ptt(rig, RIG_VFO_CURR, &actual);
    const int restored = rig_set_cache_timeout_ms(rig, HAMLIB_CACHE_PTT, previous_timeout);
    if (result != RIG_OK) {
        return result;
    }
    if (restored != RIG_OK) {
        return restored;
    }
    return (actual == RIG_PTT_OFF) == (requested == RIG_PTT_OFF) ?
           RIG_OK : -RIG_ERJCTED;
}
}

int HamlibCatPtt::release(RIG *rig)
{
    release_needed = true;
    const int result = checked_ptt(rig, RIG_PTT_OFF);
    if (result == RIG_OK) {
        release_needed = false;
    } else {
        locked_out = true;
    }
    return result;
}

int HamlibCatPtt::abort(RIG *rig)
{
    if (!release_needed) {
        return RIG_OK;
    }
    locked_out = true;
    return release(rig);
}

int HamlibCatPtt::poll(RIG *rig, int64_t now_us)
{
    return release_needed && (locked_out || now_us >= deadline_us) ?
           abort(rig) : RIG_OK;
}

int HamlibCatPtt::set(RIG *rig, ptt_t value, int64_t now_us)
{
    if (value == RIG_PTT_OFF) {
        return release(rig);
    }
    if (value != RIG_PTT_ON && value != RIG_PTT_ON_MIC && value != RIG_PTT_ON_DATA) {
        return -RIG_EINVAL;
    }
    if (!permitted || locked_out) {
        return -RIG_ENAVAIL;
    }
    if (release_needed && now_us >= deadline_us) {
        const int result = abort(rig);
        return result == RIG_OK ? -RIG_ETIMEOUT : result;
    }
    if (!release_needed) {
        deadline_us = now_us + 180000000;
        release_needed = true;
    }
    const int result = checked_ptt(rig, value);
    if (result == RIG_OK) {
        return RIG_OK;
    }
    locked_out = true;
    const int unkeyed = release(rig);
    return unkeyed == RIG_OK ? result : unkeyed;
}

int hamlib_cat_command(RIG *rig, const char *line, HamlibCatReply &reply,
                       HamlibCatPtt *ptt, int64_t now_us, HamlibCatStreams *streams)
{
    reply.length = 0;
    reply.close = false;
    reply.command_name = nullptr;
    reply.drain_pending = false;
    reply.text[0] = '\0';
    Output out{reply};
    char input[256];
    if (!line || strlen(line) >= sizeof(input)) {
        out.add("RPRT %d\n", -RIG_EINVAL);
        return -RIG_EINVAL;
    }
    strcpy(input, line);
    char *cursor = input;
    bool extended = false;
    if (*cursor == '+') {
        extended = true;
        ++cursor;
    }
    char *words[12];
    int count = 0;
    bool too_many_arguments = false;
    char *save = nullptr;
    for (char *word = strtok_r(cursor, " \t\r\n", &save); word; word = strtok_r(nullptr, " \t\r\n", &save)) {
        if (count == 12) {
            too_many_arguments = true;
            break;
        }
        words[count++] = word;
    }
    if (!count) {
        out.add("RPRT %d\n", -RIG_EINVAL);
        return -RIG_EINVAL;
    }
    if (count == 1 && !too_many_arguments &&
        (!strcmp(words[0], "q") || !strcmp(words[0], "\\quit"))) {
        reply.command_name = "quit";
        const int result = ptt ? ptt->abort(rig) : RIG_OK;
        out.add("RPRT %d\n", result);
        reply.close = true;
        return result;
    }
    const char *name = words[0][0] == '\\' ? words[0] + 1 : words[0];
    const Command *command = nullptr;
    for (const auto &candidate : commands) {
        if (!strcmp(name, candidate.name) || (candidate.alias[0] && !strcmp(name, candidate.alias))) {
            command = &candidate;
            break;
        }
    }
    if (command) {
        reply.command_name = command->name;
    }
    if (too_many_arguments) {
        out.add("RPRT %d\n", -RIG_EINVAL);
        return -RIG_EINVAL;
    }
    if (extended && strcmp(name, "chk_vfo")) {
        out.add("%s:", command ? command->name : name);
        for (int i = 1; i < count; ++i) {
            out.add(" %s", words[i]);
        }
        out.add("\n");
    }
    int result = !command ? -RIG_ENIMPL :
                 command->arguments >= 0 && count != command->arguments + 1 ? -RIG_EINVAL :
                 execute(rig, *command, words + 1, extended, out, ptt, now_us, streams, count - 1);
    if (out.failed) {
        reply.length = 0;
        out.failed = false;
        reply.drain_pending = false;
        result = -RIG_EINTERNAL;
    }
    if (extended || result != RIG_OK || (command && !command->getter)) {
        out.add("RPRT %d\n", result);
    }
    return result;
}
