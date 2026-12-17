#include "hamlib_cat_protocol.h"
#include "hamlib/rig_state.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
struct VfoState {
    freq_t frequency;
    rmode_t mode;
    pbwidth_t width;
};
VfoState rx = {14074000, RIG_MODE_USB, 2400};
VfoState tx = {14074500, RIG_MODE_USB, 2400};
vfo_t current_vfo = RIG_VFO_A;
split_t split_state = RIG_SPLIT_OFF;
int writes = 0;
int unkeys = 0;
int read_result = RIG_OK;
int combined_writes = 0;
ptt_t physical_ptt = RIG_PTT_OFF;
bool stuck_ptt = false;
int key_result = RIG_OK;
int cache_timeout = 1000;
int fresh_ptt_reads = 0;
int ptt_read_result = RIG_OK;
bool simulate_frequency_cache = false;
freq_t cached_frequency = 0;
int frequency_reads = 0;
int meter_reads = 0;
float swr = 1.5f;
int meter_read_result = RIG_OK;

VfoState &vfo_state(vfo_t vfo)
{
    return vfo == RIG_VFO_B || (vfo == RIG_VFO_CURR && current_vfo == RIG_VFO_B) ? tx : rx;
}

void set_tx_mode(rmode_t mode, pbwidth_t width)
{
    if (mode != RIG_MODE_NONE) { tx.mode = mode; }
    if (width != RIG_PASSBAND_NOCHANGE) { tx.width = width; }
}
}

extern "C" {
const char hamlib_version[] = "Hamlib test backend";
void set_meter_read_result(int result) { meter_read_result = result; }
int rig_get_freq(RIG *, vfo_t vfo, freq_t *value) {
    if (simulate_frequency_cache && cache_timeout != 0) {
        *value = cached_frequency;
    } else {
        *value = vfo_state(vfo).frequency;
        ++frequency_reads;
    }
    return read_result;
}
int rig_get_level(RIG *, vfo_t vfo, setting_t level, value_t *value) {
    assert(vfo == RIG_VFO_CURR);
    ++meter_reads;
    value->f = level == RIG_LEVEL_SWR ? swr : 25.0f;
    return read_result != RIG_OK ? read_result : meter_read_result;
}
int rig_set_freq(RIG *, vfo_t vfo, freq_t value) {
    vfo_state(vfo).frequency = value; ++writes; return RIG_OK;
}
int rig_get_mode(RIG *, vfo_t vfo, rmode_t *value, pbwidth_t *passband) {
    *value = vfo_state(vfo).mode; *passband = vfo_state(vfo).width; return read_result;
}
int rig_set_mode(RIG *, vfo_t vfo, rmode_t value, pbwidth_t passband) {
    auto &state = vfo_state(vfo);
    state.mode = value; state.width = passband; ++writes; return RIG_OK;
}
int rig_get_vfo(RIG *, vfo_t *value) { *value = current_vfo; return read_result; }
int rig_set_vfo(RIG *, vfo_t value) { current_vfo = value; ++writes; return RIG_OK; }
int rig_get_split_vfo(RIG *, vfo_t, split_t *split, vfo_t *tx) {
    *split = split_state; *tx = split_state ? RIG_VFO_B : RIG_VFO_A; return read_result;
}
int rig_set_split_vfo(RIG *, vfo_t vfo, split_t split, vfo_t tx_vfo) {
    assert(vfo == RIG_VFO_CURR);
    if (split == RIG_SPLIT_ON && tx_vfo != RIG_VFO_B) { return -RIG_ENAVAIL; }
    if (read_result != RIG_OK) { return read_result; }
    split_state = split; ++writes; return RIG_OK;
}
int rig_set_split_freq(RIG *, vfo_t vfo, freq_t value) {
    assert(vfo == RIG_VFO_TX);
    if (read_result != RIG_OK) { return read_result; }
    tx.frequency = value; split_state = RIG_SPLIT_ON; ++writes; return RIG_OK;
}
int rig_get_split_freq(RIG *, vfo_t vfo, freq_t *value) {
    assert(vfo == RIG_VFO_TX);
    *value = split_state ? tx.frequency : 0; return read_result;
}
int rig_set_split_mode(RIG *, vfo_t vfo, rmode_t mode, pbwidth_t width) {
    assert(vfo == RIG_VFO_TX);
    if (read_result != RIG_OK) { return read_result; }
    set_tx_mode(mode, width); split_state = RIG_SPLIT_ON; ++writes; return RIG_OK;
}
int rig_get_split_mode(RIG *, vfo_t vfo, rmode_t *mode, pbwidth_t *width) {
    assert(vfo == RIG_VFO_TX);
    *mode = split_state ? tx.mode : RIG_MODE_NONE;
    *width = split_state ? tx.width : 0; return read_result;
}
int rig_set_split_freq_mode(RIG *, vfo_t vfo, freq_t value, rmode_t mode, pbwidth_t width) {
    assert(vfo == RIG_VFO_TX);
    if (read_result != RIG_OK) { return read_result; }
    tx.frequency = value; set_tx_mode(mode, width);
    split_state = RIG_SPLIT_ON; ++writes; ++combined_writes; return RIG_OK;
}
int rig_get_split_freq_mode(RIG *rig, vfo_t vfo, freq_t *value, rmode_t *mode, pbwidth_t *width) {
    const int result = rig_get_split_freq(rig, vfo, value);
    return result == RIG_OK ? rig_get_split_mode(rig, vfo, mode, width) : result;
}
int rig_get_ptt(RIG *, vfo_t, ptt_t *ptt) {
    if (cache_timeout == 0) { ++fresh_ptt_reads; }
    *ptt = physical_ptt; return read_result != RIG_OK ? read_result : ptt_read_result;
}
int rig_set_ptt(RIG *, vfo_t, ptt_t ptt) {
    if (ptt == RIG_PTT_OFF) { ++unkeys; }
    if (ptt != RIG_PTT_OFF && key_result != RIG_OK) { return key_result; }
    if (read_result != RIG_OK) { return read_result; }
    if (!stuck_ptt) { physical_ptt = ptt; }
    return RIG_OK;
}
int rig_get_cache_timeout_ms(RIG *, hamlib_cache_t selection) {
    assert(selection == HAMLIB_CACHE_PTT || selection == HAMLIB_CACHE_ALL); return cache_timeout;
}
int rig_set_cache_timeout_ms(RIG *, hamlib_cache_t selection, int ms) {
    assert(selection == HAMLIB_CACHE_PTT || selection == HAMLIB_CACHE_ALL); cache_timeout = ms; return RIG_OK;
}
int rig_get_powerstat(RIG *, powerstat_t *power) { *power = RIG_POWER_ON; return read_result; }
int rig_get_lock_mode(RIG *, int *locked) { *locked = 0; return read_result; }
const char *rig_strrmode(rmode_t value) {
    return value == RIG_MODE_USB ? "USB" : value == RIG_MODE_LSB ? "LSB" :
           value == RIG_MODE_PKTUSB ? "PKTUSB" : "None";
}
rmode_t rig_parse_mode(const char *text) {
    return !strcmp(text, "USB") ? RIG_MODE_USB : !strcmp(text, "LSB") ? RIG_MODE_LSB :
           !strcmp(text, "PKTUSB") ? RIG_MODE_PKTUSB : RIG_MODE_NONE;
}
const char *rig_strvfo(vfo_t value) { return value == RIG_VFO_A ? "VFOA" : "VFOB"; }
vfo_t rig_parse_vfo(const char *text) {
    return !strcmp(text, "VFOA") ? RIG_VFO_A : !strcmp(text, "VFOB") ? RIG_VFO_B : RIG_VFO_NONE;
}
}

#ifndef HAMLIB_CAT_RADIO_MOCK_ONLY
int main(int argc, char **argv)
{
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
    caps.get_level = rig_get_level;
    state.has_get_level = RIG_LEVEL_SWR | RIG_LEVEL_RFPOWER_METER_WATTS | RIG_LEVEL_MICGAIN;
    state.rx_range_list[0] = {100000, 30000000, RIG_MODE_USB | RIG_MODE_LSB, -1, -1,
                             RIG_VFO_A | RIG_VFO_B, RIG_ANT_1, nullptr};
    state.tuning_steps[0] = {RIG_MODE_USB | RIG_MODE_LSB, 1};
    state.filters[0] = {RIG_MODE_USB | RIG_MODE_LSB, 2400};
    HamlibCatReply reply;
    if (argc == 2 && !strcmp(argv[1], "--stdio")) {
        HamlibCatPtt ptt(true);
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        char line[256];
        while (fgets(line, sizeof(line), stdin)) {
            hamlib_cat_command(&rig, line, reply, &ptt);
            fwrite(reply.text, 1, reply.length, stdout);
            fflush(stdout);
            if (reply.close) { break; }
        }
        return 0;
    }
    auto expect = [&](const char *line, const char *text, int result = RIG_OK) {
        assert(hamlib_cat_command(&rig, line, reply) == result);
        assert(reply.length == strlen(text));
        assert(!strcmp(reply.text, text));
    };
    expect("\\chk_vfo", "0\n");
    expect("f", "14074000\n");
    expect("+\\get_freq", "get_freq:\nFrequency: 14074000\nRPRT 0\n");
    expect("l SWR", "1.5\n");
    expect("+\\get_level RFPOWER_METER_WATTS",
           "get_level: RFPOWER_METER_WATTS\nLevel Value: 25\nRPRT 0\n");
    const int reads_before_unsupported = meter_reads;
    expect("l MICGAIN", "RPRT -11\n", -RIG_ENAVAIL);
    expect("L RFPOWER 0.5", "RPRT -4\n", -RIG_ENIMPL);
    state.has_get_level &= ~RIG_LEVEL_SWR;
    expect("l SWR", "RPRT -11\n", -RIG_ENAVAIL);
    caps.get_level = nullptr;
    expect("l RFPOWER_METER_WATTS", "RPRT -11\n", -RIG_ENAVAIL);
    caps.get_level = rig_get_level;
    assert(meter_reads == reads_before_unsupported);
    state.has_get_level |= RIG_LEVEL_SWR;
    swr = std::numeric_limits<float>::quiet_NaN();
    expect("l SWR", "RPRT -8\n", -RIG_EPROTO);
    swr = 1.5f;
    simulate_frequency_cache = true;
    cached_frequency = rx.frequency;
    rx.frequency = 7074000;
    const int reads_before = frequency_reads;
    expect("f", "7074000\n");
    assert(frequency_reads == reads_before + 1 && cache_timeout == 1000);
    read_result = -RIG_ETIMEOUT;
    expect("f", "RPRT -5\n", -RIG_ETIMEOUT);
    assert(cache_timeout == 1000);
    read_result = RIG_OK;
    rx.frequency = 14074000;
    simulate_frequency_cache = false;
    expect("F 14075000", "RPRT 0\n");
    expect("f", "14075000\n");
    expect("+M LSB 2100", "set_mode: LSB 2100\nRPRT 0\n");
    expect("m", "LSB\n2100\n");
    expect("V VFOB", "RPRT 0\n");
    expect("v", "VFOB\n");
    expect("V VFOA", "RPRT 0\n");
    expect("s", "0\nVFOA\n");
    expect("S 1 VFOB", "RPRT 0\n");
    expect("+s", "get_split_vfo:\nSplit: 1\nTX VFO: VFOB\nRPRT 0\n");
    expect("I 14078000", "RPRT 0\n");
    expect("+i", "get_split_freq:\nTX Frequency: 14078000\nRPRT 0\n");
    expect("\\set_split_mode USB 1800", "RPRT 0\n");
    expect("+x", "get_split_mode:\nTX Mode: USB\nTX Passband: 1800\nRPRT 0\n");
    expect("K 14079000 LSB 1700", "RPRT 0\n");
    assert(combined_writes == 1);
    expect("+\\get_split_freq_mode",
           "get_split_freq_mode:\nTX Frequency: 14079000\nTX Mode: LSB\nTX Passband: 1700\nRPRT 0\n");
    expect("K 14079500 None -1", "RPRT 0\n");
    expect("X None -1", "RPRT 0\n");
    expect("k", "14079500\nLSB\n1700\n");
    expect("f", "14075000\n");
    expect("m", "LSB\n2100\n");
    expect("v", "VFOA\n");
    expect("S 0 VFOB", "RPRT 0\n");
    expect("s", "0\nVFOA\n");
    expect("+\\stream_caps", "stream_caps:\nRPRT 0\n");
    expect("\\get_lock_mode", "0\nRPRT 0\n");
    expect("T 0", "RPRT 0\n");
    assert(unkeys == 1);
    const int writes_before = writes;
    expect("T 1", "RPRT -11\n", -RIG_ENAVAIL);
    expect("T 2", "RPRT -11\n", -RIG_ENAVAIL);
    expect("T 3", "RPRT -11\n", -RIG_ENAVAIL);
    expect("T invalid", "RPRT -1\n", -RIG_EINVAL);
    expect("\\set_ptt 1", "RPRT -11\n", -RIG_ENAVAIL);
    expect("S 1 VFOA", "RPRT -11\n", -RIG_ENAVAIL);
    expect("S 2 VFOB", "RPRT -1\n", -RIG_EINVAL);
    expect("S 1 INVALID", "RPRT -1\n", -RIG_EINVAL);
    expect("I inf", "RPRT -1\n", -RIG_EINVAL);
    expect("I -1", "RPRT -1\n", -RIG_EINVAL);
    expect("X INVALID 2400", "RPRT -1\n", -RIG_EINVAL);
    expect("X USB -2", "RPRT -1\n", -RIG_EINVAL);
    expect("K 14078000 USB", "RPRT -1\n", -RIG_EINVAL);
    expect("K 14078000 INVALID 2400", "RPRT -1\n", -RIG_EINVAL);
    expect("K nan USB 2400", "RPRT -1\n", -RIG_EINVAL);
    expect("K 14078000 USB 2400 extra", "RPRT -1\n", -RIG_EINVAL);
    expect("w TX;", "RPRT -4\n", -RIG_ENIMPL);
    expect("F nan", "RPRT -1\n", -RIG_EINVAL);
    expect("F 123garbage", "RPRT -1\n", -RIG_EINVAL);
    expect("M USB", "RPRT -1\n", -RIG_EINVAL);
    expect("M INVALID 2400", "RPRT -1\n", -RIG_EINVAL);
    expect("M USB 2147483647000000000000", "RPRT -1\n", -RIG_EINVAL);
    expect("f extra", "RPRT -1\n", -RIG_EINVAL);
    assert(writes == writes_before);
    assert(unkeys == 1);
    read_result = -RIG_ETIMEOUT;
    expect("+f", "get_freq:\nRPRT -5\n", -RIG_ETIMEOUT);
    expect("l SWR", "RPRT -5\n", -RIG_ETIMEOUT);
    expect("T 0", "RPRT -5\n", -RIG_ETIMEOUT);
    expect("S 1 VFOB", "RPRT -5\n", -RIG_ETIMEOUT);
    expect("I 14078000", "RPRT -5\n", -RIG_ETIMEOUT);
    expect("X USB 2400", "RPRT -5\n", -RIG_ETIMEOUT);
    expect("K 14078000 USB 2400", "RPRT -5\n", -RIG_ETIMEOUT);
    expect("+i", "get_split_freq:\nRPRT -5\n", -RIG_ETIMEOUT);
    expect("x", "RPRT -5\n", -RIG_ETIMEOUT);
    expect("k", "RPRT -5\n", -RIG_ETIMEOUT);
    assert(writes == writes_before);
    read_result = RIG_OK;
    assert(hamlib_cat_command(&rig, "\\dump_state", reply) == RIG_OK);
    assert(strstr(reply.text, "0 0 0 0 0 0 0\n0 0 0 0 0 0 0\n"));
    assert(strstr(reply.text, "ptt_type=0x0\n"));
    assert(strstr(reply.text, "has_set_freq=1\nhas_get_freq=1\n"));
    char meter_mask[40];
    std::snprintf(meter_mask, sizeof(meter_mask), "0x%llx\n0x0\n",
                  static_cast<unsigned long long>(RIG_LEVEL_SWR | RIG_LEVEL_RFPOWER_METER_WATTS));
    assert(strstr(reply.text, meter_mask));
    assert(!strcmp(reply.text + reply.length - 5, "done\n"));
    assert(hamlib_cat_command(nullptr, "f", reply) == -RIG_EIO);
    expect("q", "RPRT 0\n");
    assert(reply.close);
    expect("\\quit", "RPRT 0\n");
    assert(reply.close);
    expect("+q", "RPRT 0\n");
    assert(reply.close);
    {
        HamlibCatPtt disabled;
        assert(disabled.set(&rig, RIG_PTT_ON, 0) == -RIG_ENAVAIL);
        HamlibCatPtt ptt(true);
        assert(ptt.set(&rig, RIG_PTT_ON, 1000000) == RIG_OK);
        assert(physical_ptt != RIG_PTT_OFF && cache_timeout == 1000);
        assert(hamlib_cat_command(&rig, "F 7074000", reply, &ptt, 2000000) == -RIG_ERJCTED);
        assert(hamlib_cat_command(&rig, "l SWR", reply, &ptt, 2000000) == RIG_OK);
        assert(!strcmp(reply.text, "1.5\n"));
        assert(ptt.set(&rig, RIG_PTT_ON, 180000000) == RIG_OK);
        assert(ptt.poll(&rig, 180999999) == RIG_OK && ptt.active());
        assert(ptt.poll(&rig, 181000000) == RIG_OK);
        assert(ptt.tripped() && !ptt.active() && physical_ptt == RIG_PTT_OFF);
        assert(ptt.set(&rig, RIG_PTT_ON, 182000000) == -RIG_ENAVAIL);
        assert(ptt.set(&rig, RIG_PTT_OFF, 182000000) == RIG_OK);
        assert(ptt.set(&rig, RIG_PTT_ON, 183000000) == -RIG_ENAVAIL);
    }
    {
        HamlibCatPtt ptt(true);
        assert(ptt.set(&rig, RIG_PTT_ON_DATA, 0) == RIG_OK);
        assert(ptt.set(&rig, RIG_PTT_OFF, 1000000) == RIG_OK);
        assert(!ptt.tripped() && !ptt.active());
        assert(ptt.set(&rig, RIG_PTT_ON_MIC, 2000000) == RIG_OK);
        assert(hamlib_cat_command(&rig, "q", reply, &ptt, 3000000) == RIG_OK);
        assert(!strcmp(reply.text, "RPRT 0\n") && reply.close);
        assert(ptt.tripped() && physical_ptt == RIG_PTT_OFF);
    }
    {
        HamlibCatPtt ptt(true);
        assert(ptt.set(&rig, RIG_PTT_ON, 0) == RIG_OK);
        stuck_ptt = true;
        assert(ptt.abort(&rig) == -RIG_ERJCTED);
        assert(ptt.active() && ptt.tripped());
        stuck_ptt = false;
        assert(ptt.poll(&rig, 1000000) == RIG_OK);
        assert(!ptt.active() && physical_ptt == RIG_PTT_OFF && ptt.tripped());
    }
    {
        HamlibCatPtt ptt(true);
        key_result = -RIG_ETIMEOUT;
        const int before = unkeys;
        assert(ptt.set(&rig, RIG_PTT_ON, 0) == -RIG_ETIMEOUT);
        assert(unkeys == before + 1 && ptt.tripped() && !ptt.active());
        key_result = RIG_OK;
        HamlibCatPtt readback_failure(true);
        stuck_ptt = true;
        assert(readback_failure.set(&rig, RIG_PTT_ON, 0) == -RIG_ERJCTED);
        assert(readback_failure.tripped() && !readback_failure.active());
        stuck_ptt = false;
    }
    {
        HamlibCatPtt ptt(true);
        assert(ptt.set(&rig, RIG_PTT_ON, 0) == RIG_OK);
        ptt_read_result = -RIG_ETIMEOUT;
        assert(ptt.abort(&rig) == -RIG_ETIMEOUT);
        assert(ptt.active() && ptt.tripped());
        ptt_read_result = RIG_OK;
        assert(ptt.poll(&rig, 1000000) == RIG_OK && !ptt.active());
        assert(cache_timeout == 1000 && fresh_ptt_reads > 0);
    }
    std::puts("Hamlib CAT protocol: discovery, CAT operations, strict errors and TX rejection passed");
    std::puts("Bench CAT PTT: exact 180s boundary, nonrenewable deadline, checked unkey, fault latch and retry passed");
}
#endif
