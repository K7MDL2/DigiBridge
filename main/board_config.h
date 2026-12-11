#pragma once

#include "esp_err.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_DIGIBRIDGE_ESP32_S3_USB_OTG
#include "driver/gpio.h"
#endif

namespace digibridge {

#if CONFIG_DIGIBRIDGE_ESP32_S3_USB_OTG

inline constexpr const char *kBoardName = "ESP32-S3-USB-OTG";
inline constexpr bool kBoardHasUsbHostPowerControl = true;

// ESP32-S3-USB-OTG host mux and VBUS power-control GPIOs.
inline constexpr gpio_num_t kPinDevVbusEn = GPIO_NUM_12;
inline constexpr gpio_num_t kPinBoostEn = GPIO_NUM_13;
inline constexpr gpio_num_t kPinLimitEn = GPIO_NUM_17;
inline constexpr gpio_num_t kPinUsbSel = GPIO_NUM_18;

inline void board_init_usb_host(const char *tag) {
    const gpio_config_t board_outputs = {
        .pin_bit_mask = (1ULL << kPinDevVbusEn) | (1ULL << kPinBoostEn) |
                        (1ULL << kPinLimitEn) | (1ULL << kPinUsbSel),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&board_outputs));
    ESP_ERROR_CHECK(gpio_set_level(kPinDevVbusEn, 0));
    ESP_ERROR_CHECK(gpio_set_level(kPinBoostEn, 0));
    ESP_ERROR_CHECK(gpio_set_level(kPinLimitEn, 0));
    ESP_ERROR_CHECK(gpio_set_level(kPinUsbSel, 1));
    ESP_ERROR_CHECK(gpio_set_level(kPinDevVbusEn, 1));
    ESP_ERROR_CHECK(gpio_set_level(kPinLimitEn, 1));
    ESP_LOGI(tag,
             "Board: %s; USB host selected, current-limited power supplied from USB_DEV",
             kBoardName);
}

#elif CONFIG_DIGIBRIDGE_BOARD_ESP32_S3_DEVKITC_1

inline constexpr const char *kBoardName = "ESP32-S3-DevKitC-1";
inline constexpr bool kBoardHasUsbHostPowerControl = false;

// Stock ESP32-S3-DevKitC-1 uses native USB OTG directly on GPIO19 (D-) / GPIO20 (D+)
// and the USB-UART bridge on UART0 (GPIO43 TX / GPIO44 RX).
// There are no USB mux or software-controlled host VBUS power GPIOs.
inline void board_init_usb_host(const char *tag) {
    ESP_LOGI(tag,
             "Board: %s; native USB host on GPIO19/20, console on UART0 (GPIO43/44); "
             "no software host VBUS power control",
             kBoardName);
}

#elif CONFIG_DIGIBRIDGE_BOARD_ESP32_P4_WIFI6_POE_ETH

inline constexpr const char *kBoardName = "ESP32-P4-WIFI6-POE-ETH";
inline constexpr bool kBoardHasUsbHostPowerControl = false;

inline void board_init_usb_host(const char *tag) {
    ESP_LOGI(tag, "Board: %s; USB-A host, USB-C UART console; verify host VBUS supply",
             kBoardName);
}

#else
#error "No DigiBridge target board selected in menuconfig (DigiBridge -> Target board)"
#endif

}  // namespace digibridge
