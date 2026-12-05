#pragma once

#include <cstddef>
#include <cstdint>
#include "esp_err.h"

esp_err_t start_audio_capture_diagnostic();
bool audio_tx_ready();
esp_err_t audio_tx_enqueue(const uint8_t *pcm, size_t length, uint32_t session);
void audio_tx_flush();
