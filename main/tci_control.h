#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

enum class CatControlKind { Frequency, Mode, Ptt, Query };

struct CatControl {
    CatControlKind kind;
    uint32_t value;
    bool tci_audio;
};

struct TciTxWatchdog {
    enum class Timeout { None, Startup, Audio };

    static constexpr int64_t kAudioTimeoutUs = 1500000;

    void request(int64_t now, bool confirmed)
    {
        phase = confirmed ? Timeout::Audio : Timeout::Startup;
        deadline = now + (confirmed ? kAudioTimeoutUs : 2000000);
    }

    void confirm(int64_t now)
    {
        if (phase == Timeout::Startup) {
            phase = Timeout::Audio;
            deadline = now + kAudioTimeoutUs;
        }
    }

    void audio(int64_t now)
    {
        if (phase == Timeout::Audio) {
            deadline = now + kAudioTimeoutUs;
        }
    }

    void cancel()
    {
        phase = Timeout::None;
    }

    Timeout expired(int64_t now) const
    {
        return now > deadline ? phase : Timeout::None;
    }

private:
    Timeout phase = Timeout::None;
    int64_t deadline = 0;
};

inline bool pop_k3_command(char *sequence, char *command, size_t capacity)
{
    const char *end = std::strchr(sequence, ';');
    if (!end || static_cast<size_t>(end - sequence) + 1 >= capacity) {
        return false;
    }
    const size_t length = static_cast<size_t>(end - sequence) + 1;
    std::memcpy(command, sequence, length);
    command[length] = '\0';
    std::memmove(sequence, sequence + length, std::strlen(sequence + length) + 1);
    return true;
}

inline bool parse_decimal(const char *text, uint32_t &value)
{
    if (!*text) {
        return false;
    }
    value = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9' ||
            value > (UINT32_MAX - static_cast<unsigned>(*text - '0')) / 10) {
            return false;
        }
        value = value * 10 + static_cast<unsigned>(*text - '0');
    }
    return true;
}

inline const char *k3_mode_name(unsigned mode, unsigned data_mode)
{
    switch (mode) {
    case 1: return "lsb";
    case 2: return "usb";
    case 3:
    case 7: return "cw";
    case 4: return "nfm";
    case 5: return "am";
    case 6: return data_mode == 1 || data_mode == 2 ? "digl" : "digu";
    case 9: return data_mode == 1 || data_mode == 2 ? "digu" : "digl";
    default: return nullptr;
    }
}

inline bool parse_tci_control(const char *text, CatControl &control)
{
    control = {};
    if (std::strcmp(text, "vfo:0,0") == 0 ||
        std::strcmp(text, "modulation:0") == 0 || std::strcmp(text, "trx:0") == 0) {
        control.kind = CatControlKind::Query;
        return true;
    }
    if (std::strncmp(text, "vfo:0,0,", 8) == 0) {
        control.kind = CatControlKind::Frequency;
        return parse_decimal(text + 8, control.value) && control.value != 0;
    }
    if (std::strncmp(text, "modulation:0,", 13) == 0) {
        control.kind = CatControlKind::Mode;
        const char *name = text + 13;
        const char *names[] = {"lsb", "usb", "cw", "nfm", "am", "digu", "digl",
                               "sam", "dsb", "wfm", "fm"};
        const unsigned modes[] = {1, 2, 3, 4, 5, 6, 9, 5, 5, 4, 4};
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
            if (std::strcmp(name, names[i]) == 0) {
                control.value = modes[i];
                return true;
            }
        }
        return false;
    }
    control.kind = CatControlKind::Ptt;
    if (std::strcmp(text, "trx:0,false") == 0 ||
        std::strcmp(text, "trx:0,false,tci") == 0 ||
        std::strcmp(text, "trx:0,false,mic") == 0) {
        return true;
    }
    if (std::strcmp(text, "trx:0,true") == 0 ||
        std::strcmp(text, "trx:0,true,tci") == 0 ||
        std::strcmp(text, "trx:0,true,mic") == 0) {
        control.value = 1;
        control.tci_audio = std::strcmp(text, "trx:0,true,tci") == 0;
        return true;
    }
    return false;
}

inline uint32_t read_le32(const uint8_t *bytes)
{
    return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
}

inline bool decode_tci_tx(const uint8_t *bytes, size_t length, uint8_t *pcm,
                          size_t capacity, size_t &pcm_length)
{
    pcm_length = 0;
    if (length < 64 || read_le32(bytes) != 0 || read_le32(bytes + 4) != 48000 ||
        read_le32(bytes + 8) != 3 || read_le32(bytes + 24) != 2 ||
        read_le32(bytes + 28) != 2) {
        return false;
    }
    const uint32_t floats = read_le32(bytes + 20);
    if (floats == 0 || (floats & 1) || floats > 4096 ||
        length != 64 + static_cast<size_t>(floats) * 4 ||
        capacity < static_cast<size_t>(floats) * 2) {
        return false;
    }
    for (uint32_t i = 0; i < floats; ++i) {
        // Forward conversion is also safe in-place: PCM stays behind unread floats.
        const uint32_t bits = read_le32(bytes + 64 + i * 4);
        float sample;
        static_assert(sizeof(sample) == sizeof(bits), "TCI requires float32");
        std::memcpy(&sample, &bits, sizeof(sample));
        if (!std::isfinite(sample)) {
            return false;
        }
        const int32_t scaled = sample >= 1.0f ? 32767 :
                               sample <= -1.0f ? -32768 :
                               static_cast<int32_t>(sample * 32768.0f);
        const uint16_t value = static_cast<uint16_t>(scaled);
        pcm[i * 2] = static_cast<uint8_t>(value);
        pcm[i * 2 + 1] = static_cast<uint8_t>(value >> 8);
    }
    pcm_length = static_cast<size_t>(floats) * 2;
    return true;
}
