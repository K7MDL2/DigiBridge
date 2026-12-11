#include "sdkconfig.h"

#if CONFIG_DIGIBRIDGE_USBIP
#include "board_config.h"
#include "ethernet_network.h"

#include <system_error>
#include <thread>

#include "esp_eth.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_pthread.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "usb/usb_host.h"
#include "esp32_handler/Esp32Server.h"

static const char *TAG = "usbip";
static SemaphoreHandle_t got_ip;

static void network_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
        const auto *event = static_cast<const ip_event_got_ip_t *>(data);
        ESP_LOGI(TAG, "USB/IP endpoint " IPSTR ":3240", IP2STR(&event->ip_info.ip));
        xSemaphoreGive(got_ip);
    } else if ((base == ETH_EVENT &&
                (id == ETHERNET_EVENT_DISCONNECTED || id == ETHERNET_EVENT_STOP)) ||
               (base == IP_EVENT && id == IP_EVENT_ETH_LOST_IP)) {
        ESP_LOGW(TAG, "Ethernet lost; USB/IP has no radio PTT watchdog");
    }
}

static void usb_events(void *)
{
    for (;;) {
        uint32_t flags = 0;
        const esp_err_t err = usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "USB host event error: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

static void usbip_worker()
{
    ESP_LOGW(TAG, "Experimental USB/IP: trusted LAN only; no CAT/PTT watchdog");
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    got_ip = xSemaphoreCreateBinary();
    if (!got_ip) {
        ESP_LOGE(TAG, "Cannot create Ethernet readiness semaphore");
        return;
    }
    start_p4_ethernet(network_event);
    xSemaphoreTake(got_ip, portMAX_DELAY);

    digibridge::board_init_usb_host(TAG);
    usb_host_config_t host_config = {};
    host_config.intr_flags = ESP_INTR_FLAG_LEVEL1;
    host_config.fsls_only = true;
    ESP_ERROR_CHECK(usb_host_install(&host_config));

    usbipdcpp::Esp32Server server;
    server.init_client();
    if (xTaskCreate(usb_events, "usb_events", 4096, nullptr, 10, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Cannot create USB host event task");
        return;
    }
    ESP_LOGI(TAG, "USB host forced to full/low speed for DigiRig hub compatibility");

    asio::ip::tcp::endpoint endpoint(asio::ip::tcp::v4(), 3240);
    const auto err = server.start(endpoint);
    if (err) {
        ESP_LOGE(TAG, "USB/IP server failed: %s", err.message().c_str());
        return;
    }
    ESP_LOGI(TAG, "USB/IP server listening on TCP 3240");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void start_usbip_mode()
{
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    cfg.stack_size = 8192;
    cfg.thread_name = "usbip_main";
    ESP_ERROR_CHECK(esp_pthread_set_cfg(&cfg));
    try {
        std::thread worker(usbip_worker);
        worker.join();
    } catch (const std::system_error &err) {
        ESP_LOGE(TAG, "Cannot run USB/IP thread: %s", err.what());
    }
}
#endif
