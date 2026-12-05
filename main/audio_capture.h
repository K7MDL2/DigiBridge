#pragma once

#include <cstddef>
#include <cstdint>
#include "esp_err.h"
#include "audio_level_command.h"

struct AudioLevelState {
    unsigned rx_percent = 100;
    bool tx_connected = false;
    bool tx_ready = false;
    bool tx_controls_available = false;
    int tx_percent = -1;
    int16_t tx_db = 0;
    int16_t tx_min = 0;
    int16_t tx_max = 0;
    int16_t tx_res = 0;
    bool tx_muted = false;
};

esp_err_t start_audio_capture_diagnostic();
bool audio_tx_ready();
esp_err_t audio_tx_enqueue(const uint8_t *pcm, size_t length, uint32_t session);
void audio_tx_flush();
float audio_rx_gain();
esp_err_t audio_level_control(const AudioLevelCommand &command, AudioLevelState &state);
