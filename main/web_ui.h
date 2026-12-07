#pragma once

#include <cstddef>

#include "esp_err.h"

esp_err_t start_web_ui();
bool web_ui_auth_configured();
bool web_ui_auth_username(char *out, size_t out_size);
esp_err_t web_ui_set_auth(const char *username, const char *password);
esp_err_t web_ui_clear_auth();
