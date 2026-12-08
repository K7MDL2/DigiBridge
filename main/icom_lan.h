#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

#if CONFIG_DIGIBRIDGE_ICOM_LAN

esp_err_t start_icom_lan();
void icom_lan_set_enabled(bool enabled);
bool icom_lan_is_enabled();
void icom_lan_set_network_up(bool up, uint32_t ipv4_host_order);
void icom_lan_rx_audio(const uint8_t *pcm16_mono, size_t length);
bool icom_lan_client_active();
bool icom_lan_tx_active();
bool icom_lan_tx_confirm_pending();
uint32_t icom_lan_tx_generation();
void icom_lan_stop_tx();
void icom_lan_on_k3_reply(const char *reply, size_t len);
void icom_lan_status(char *out, size_t out_size);
esp_err_t icom_lan_set_credentials(const char *user, const char *pass);
void icom_lan_get_username(char *out, size_t out_size);

#else

inline esp_err_t start_icom_lan() { return ESP_OK; }
inline void icom_lan_set_enabled(bool) {}
inline bool icom_lan_is_enabled() { return false; }
inline void icom_lan_set_network_up(bool, uint32_t) {}
inline void icom_lan_rx_audio(const uint8_t *, size_t) {}
inline bool icom_lan_client_active() { return false; }
inline bool icom_lan_tx_active() { return false; }
inline bool icom_lan_tx_confirm_pending() { return false; }
inline uint32_t icom_lan_tx_generation() { return 0; }
inline void icom_lan_stop_tx() {}
inline void icom_lan_on_k3_reply(const char *, size_t) {}
inline void icom_lan_status(char *out, size_t out_size) {
    if (out && out_size) out[0] = '\0';
}

#endif

// Raw K3 CAT command queue provided by main.cpp (e.g. "SQ128;SQ;").
esp_err_t cat_queue_raw(const char *cmd);
