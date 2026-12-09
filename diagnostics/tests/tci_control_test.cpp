#include "tci_control.h"

#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>

static void put_word(std::vector<uint8_t> &bytes, size_t offset, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<uint8_t>(value >> (8 * i));
    }
}

static std::vector<uint8_t> tx_packet(const std::vector<float> &samples)
{
    std::vector<uint8_t> bytes(64 + samples.size() * 4);
    put_word(bytes, 4, 48000);
    put_word(bytes, 8, 3);
    put_word(bytes, 20, samples.size());
    put_word(bytes, 24, 2);
    put_word(bytes, 28, 2);
    for (size_t i = 0; i < samples.size(); ++i) {
        uint32_t bits;
        std::memcpy(&bits, &samples[i], sizeof(bits));
        put_word(bytes, 64 + i * 4, bits);
    }
    return bytes;
}

int main()
{
    TciTxWatchdog watchdog;
    using Timeout = TciTxWatchdog::Timeout;
    watchdog.request(0, false);
    assert(watchdog.expired(546000) == Timeout::None);
    watchdog.confirm(546000);
    assert(watchdog.expired(580000) == Timeout::None);
    watchdog.audio(580000);
    watchdog.confirm(900000);
    assert(watchdog.expired(1080000) == Timeout::None);
    assert(watchdog.expired(1080001) == Timeout::Audio);

    watchdog.request(2000000, false);
    watchdog.audio(3900000);
    assert(watchdog.expired(4000000) == Timeout::None);
    assert(watchdog.expired(4000001) == Timeout::Startup);
    watchdog.cancel();
    watchdog.confirm(4100000);
    watchdog.audio(4200000);
    assert(watchdog.expired(5000000) == Timeout::None);

    watchdog.request(5000000, true);
    assert(watchdog.expired(5500000) == Timeout::None);
    assert(watchdog.expired(5500001) == Timeout::Audio);

    char sequence[] = "RX;TQ;FA00014074000;FA;MD6;DT0;MD;DT;";
    char command[16] = {};
    for (const char *expected : {"RX;", "TQ;", "FA00014074000;", "FA;",
                                 "MD6;", "DT0;", "MD;", "DT;"}) {
        assert(pop_k3_command(sequence, command, sizeof(command)));
        assert(std::strcmp(command, expected) == 0);
        assert(std::strchr(command, ';') == command + std::strlen(command) - 1);
    }
    assert(!pop_k3_command(sequence, command, sizeof(command)));
    char incomplete[] = "TX";
    assert(!pop_k3_command(incomplete, command, sizeof(command)));
    char too_long[] = "FA00014074000;FA;";
    assert(!pop_k3_command(too_long, command, 8));
    assert(std::strcmp(too_long, "FA00014074000;FA;") == 0);

    CatControl control = {};
    assert(parse_tci_control("vfo:0,0,14074000", control));
    assert(control.kind == CatControlKind::Frequency && control.value == 14074000);
    for (const char *bad : {"vfo:1,0,14074000", "vfo:0,1,14074000", "vfo:0,0,",
                            "vfo:0,0,0", "vfo:0,0,-1", "vfo:0,0,4294967296",
                            "vfo:0,0,14074000junk", "vfo:0,0,14074000,RX"}) {
        assert(!parse_tci_control(bad, control));
    }
    assert(parse_tci_control("modulation:0,digu", control) && control.value == 6);
    assert(parse_tci_control("modulation:0,digl", control) && control.value == 9);
    const struct {
        const char *name;
        unsigned mode;
    } mode_cases[] = {
        {"lsb", 1}, {"usb", 2}, {"cw", 3}, {"nfm", 4}, {"am", 5},
        {"digu", 6}, {"digl", 9}, {"sam", 5}, {"dsb", 5},
        {"wfm", 4}, {"fm", 4},
    };
    for (const auto &test : mode_cases) {
        char request[32];
        std::snprintf(request, sizeof(request), "modulation:0,%s", test.name);
        assert(parse_tci_control(request, control));
        assert(control.kind == CatControlKind::Mode && control.value == test.mode);
    }
    for (const char *bad : {"modulation:0,", "modulation:0,unknown",
                            "modulation:0,samjunk", "modulation:0,wfm,extra",
                            "modulation:1,sam"}) {
        assert(!parse_tci_control(bad, control));
    }
    assert(parse_tci_control("trx:0,true,tci", control) && control.value && control.tci_audio);
    assert(parse_tci_control("trx:0,true,mic", control) && control.value && !control.tci_audio);
    assert(parse_tci_control("trx:0,true", control) && control.value && !control.tci_audio);
    assert(parse_tci_control("trx:0,false", control) && !control.value);
    assert(parse_tci_control("trx:0,false,tci", control) && !control.value);
    assert(parse_tci_control("trx:0,false,mic", control) && !control.value);
    assert(!parse_tci_control("trx:1,true,tci", control));
    assert(!parse_tci_control("trx:0,false,junk", control));
    assert(!parse_tci_control("trx:0,true,junk", control));

    uint8_t pcm[8192] = {};
    size_t length = 0;
    auto bytes = tx_packet({-1.0f, 1.0f, 0.5f, -0.5f, 2.0f, -2.0f});
    assert(decode_tci_tx(bytes.data(), bytes.size(), pcm, sizeof(pcm), length));
    const uint8_t expected[] = {0x00, 0x80, 0xff, 0x7f, 0x00, 0x40,
                                0x00, 0xc0, 0xff, 0x7f, 0x00, 0x80};
    assert(length == sizeof(expected) && std::memcmp(pcm, expected, length) == 0);
    auto inplace = bytes;
    assert(decode_tci_tx(inplace.data(), inplace.size(), inplace.data(), inplace.size(), length));
    assert(length == sizeof(expected) && std::memcmp(inplace.data(), expected, length) == 0);
    assert(!decode_tci_tx(bytes.data(), bytes.size() - 1, pcm, sizeof(pcm), length));
    assert(!decode_tci_tx(bytes.data(), bytes.size(), pcm, 4, length));
    for (size_t offset : {size_t(0), size_t(4), size_t(8), size_t(24), size_t(28)}) {
        auto bad = bytes;
        put_word(bad, offset, 7);
        assert(!decode_tci_tx(bad.data(), bad.size(), pcm, sizeof(pcm), length));
    }
    bytes = tx_packet({std::numeric_limits<float>::quiet_NaN(), 0.0f});
    assert(!decode_tci_tx(bytes.data(), bytes.size(), pcm, sizeof(pcm), length));
    bytes = tx_packet({0.0f, std::numeric_limits<float>::infinity()});
    assert(!decode_tci_tx(bytes.data(), bytes.size(), pcm, sizeof(pcm), length));
    bytes = tx_packet({0.0f});
    assert(!decode_tci_tx(bytes.data(), bytes.size(), pcm, sizeof(pcm), length));
    bytes = tx_packet(std::vector<float>(4096, 0.25f));
    assert(decode_tci_tx(bytes.data(), bytes.size(), pcm, sizeof(pcm), length) && length == 8192);
    bytes = tx_packet(std::vector<float>(4098, 0.25f));
    assert(!decode_tci_tx(bytes.data(), bytes.size(), pcm, sizeof(pcm), length));
    std::puts("TCI control, TX watchdog and PCM conversion tests passed.");
}
