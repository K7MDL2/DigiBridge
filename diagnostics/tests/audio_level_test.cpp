#include "audio_level_command.h"

#include <cassert>
#include <cstdio>
#include <initializer_list>

int main()
{
    AudioLevelCommand command;
    assert(parse_audio_level_command("audio", command));
    assert(command.action == AudioLevelAction::Status);
    assert(parse_audio_level_command("audio help", command));
    assert(command.action == AudioLevelAction::Help);
    assert(parse_audio_level_command("  audio rx  0  ", command));
    assert(command.action == AudioLevelAction::Rx && command.percent == 0);
    assert(parse_audio_level_command("audio tx 100", command));
    assert(command.action == AudioLevelAction::Tx && command.percent == 100);
    for (const char *invalid : {"audio rx", "audio tx -1", "audio rx 101",
                               "audio tx 999999999999", "audio rx 50%",
                               "audio rx 50 extra", "audiohelp", "audio help extra"}) {
        assert(!parse_audio_level_command(invalid, command));
    }
    assert(audio_volume_range_valid(-7264, -16, 48));
    assert(!audio_volume_range_valid(-7264, -16, 0));
    assert(!audio_volume_range_valid(0, 0, 48));
    assert(!audio_volume_range_valid(-7264, -15, 48));
    assert(audio_volume_target(0, -7264, -16, 48) == -7264);
    assert(audio_volume_target(100, -7264, -16, 48) == -16);
    for (unsigned percent = 1; percent <= 100; ++percent) {
        const int16_t target = audio_volume_target(percent, -7264, -16, 48);
        assert(target >= -7264 && target <= -16 && (target + 7264) % 48 == 0);
    }
    assert(audio_rx_scale(100) * -0.5f == -0.5f);
    assert(audio_rx_scale(0) * 0.5f == 0.0f);
    assert(audio_rx_scale(25) * -0.5f == -0.125f);
    assert(audio_tx_readback_valid(50, -3520, false, -7264, -16));
    assert(!audio_tx_readback_valid(50, 0, false, -7264, -16));
    assert(!audio_tx_readback_valid(50, -3520, true, -7264, -16));
    assert(audio_tx_readback_valid(0, -64, true, -7264, -16));
    uint8_t record[5];
    encode_audio_saved_tx({50, -3520, false}, record);
    AudioSavedTx restored;
    assert(decode_audio_saved_tx(record, sizeof(record), restored));
    assert(restored.percent == 50 && restored.db == -3520 && !restored.muted);
    record[0] = 2;
    assert(!decode_audio_saved_tx(record, sizeof(record), restored));
    record[0] = 1;
    record[4] = 1;
    assert(!decode_audio_saved_tx(record, sizeof(record), restored));
    assert(!decode_audio_saved_tx(record, 4, restored));
    std::puts("Audio level parser, quantization and RX attenuation tests passed");
}
