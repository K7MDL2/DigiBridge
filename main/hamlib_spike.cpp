#include "sdkconfig.h"

#if CONFIG_DIGIBRIDGE_HAMLIB_SPIKE
#include <atomic>
#include <cstring>
#include <memory>

#include "board_config.h"
#include "ethernet_network.h"
#include "hamlib_cat_server.h"
#include "esp_eth.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hamlib/rig.h"
#include "hamlib/port.h"
#include "hamlib_usb_port.h"
#include "nvs_flash.h"
#include "usb/usb_host.h"
#include "usb/vcp_cp210x.hpp"
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
#include "audio_capture.h"
#include "hamlib_rx_stream.h"
#include "esp_random.h"
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
#include "hamlib_tx_stream.h"

HamlibTxStream &hamlib_transmit_stream()
{
    static HamlibTxStream stream(esp_random);
    return stream;
}
#endif

HamlibRxStream &hamlib_receive_stream()
{
    static HamlibRxStream stream(esp_random
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
                                 , &hamlib_transmit_stream()
#endif
                                 );
    return stream;
}
#endif

namespace {
constexpr const char *tag = "hamlib_spike";
std::atomic<bool> disconnected{false};
std::atomic<bool> network_up{false};
std::atomic<uint32_t> network_epoch{0};
HamlibCatServer cat_server;

void network_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
        const auto *event = static_cast<const ip_event_got_ip_t *>(data);
        network_up.store(true);
        network_epoch.fetch_add(1);
        ESP_LOGI(tag, "Hamlib CAT endpoint " IPSTR ":4532 (available after K3 opens)",
                 IP2STR(&event->ip_info.ip));
    } else if ((base == ETH_EVENT &&
                (id == ETHERNET_EVENT_DISCONNECTED || id == ETHERNET_EVENT_STOP)) ||
               (base == IP_EVENT && id == IP_EVENT_ETH_LOST_IP)) {
        network_up.store(false);
        network_epoch.fetch_add(1);
        ESP_LOGW(tag, "Ethernet lost; invalidating CAT client session");
    }
}

void serial_event(const cdc_acm_host_dev_event_data_t *event, void *)
{
    if (event->type == CDC_ACM_HOST_DEVICE_DISCONNECTED ||
        event->type == CDC_ACM_HOST_ERROR) {
        ESP_LOGE(tag, "USB CAT event %d; stopping Hamlib session", int(event->type));
        disconnected.store(true);
        hamlib_usb_detach();
    }
}

void usb_events(void *)
{
    for (;;) {
        uint32_t flags = 0;
        const esp_err_t err = usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (err != ESP_OK) {
            ESP_LOGE(tag, "USB event handling failed: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
void rx_audio_service(void *)
{
    auto &stream = hamlib_receive_stream();
    ESP_LOGI(tag, "Independent Hamlib RX UDP service started");
    for (;;) {
        const int result = stream.poll(esp_timer_get_time());
        if (result != RIG_OK) {
            ESP_LOGW(tag, "RX audio service failed/closed: %d", result);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
#endif

bool check(int result, const char *operation)
{
    if (result != RIG_OK) {
        ESP_LOGE(tag, "%s failed: %s (%d)", operation, rigerror(result), result);
        return false;
    }
    return true;
}
}

void start_hamlib_spike()
{
    ESP_LOGW(tag, "Hamlib/K3 CAT diagnostic: Ethernet TCP 4532; %s",
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
             "native RX/TX audio");
#elif CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
             "native RX audio; TX audio disabled");
#else
             "audio disabled");
#endif
    ESP_LOGW(tag, "Keep RF physically inhibited: upstream rig_open changes CAT initialization settings");
    ESP_LOGI(tag, "Upstream Hamlib 9cab68931351eb619cc0e7d4b3314cad021698cd");
    rig_set_debug(RIG_DEBUG_WARN);
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    start_p4_ethernet(network_event);
    digibridge::board_init_usb_host(tag);
    usb_host_config_t host = {};
    host.intr_flags = ESP_INTR_FLAG_LEVEL1;
    host.fsls_only = true;
    ESP_ERROR_CHECK(usb_host_install(&host));
    ESP_ERROR_CHECK(cdc_acm_host_install(nullptr));
    esp_usb::VCP::register_driver<esp_usb::CP210x>();
    if (xTaskCreate(usb_events, "hamlib_usb", 4096, nullptr, 10, nullptr) != pdPASS) {
        ESP_LOGE(tag, "Cannot create USB event task");
        return;
    }
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
    hamlib_receive_stream();
    if (xTaskCreate(rx_audio_service, "hamlib_rx", 4096, nullptr, 5, nullptr) != pdPASS) {
        ESP_LOGE(tag, "Cannot create Hamlib RX transport task");
        return;
    }
    ESP_ERROR_CHECK(start_audio_capture_diagnostic());
#endif
    cdc_acm_host_device_config_t config = {};
    config.connection_timeout_ms = 3000;
    config.in_buffer_size = 512;
    config.out_buffer_size = 512;
    config.event_cb = serial_event;
    config.data_cb = hamlib_usb_receive;
    for (;;) {
        ESP_LOGI(tag, "Waiting for DigiRig CP210x");
        disconnected.store(false);
        std::unique_ptr<CdcAcmDevice> serial(esp_usb::VCP::open(0x10c4, 0xea60, &config));
        if (!serial) {
            ESP_LOGW(tag, "CP210x not present; retrying");
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        ESP_ERROR_CHECK(hamlib_usb_attach(serial.get()));
        if (disconnected.load()) {
            hamlib_usb_detach();
            continue;
        }
        const size_t free_before = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        RIG *rig = rig_init(RIG_MODEL_K3);
        if (!rig) {
            ESP_LOGE(tag, "Hamlib K3 initialization failed");
            hamlib_usb_detach();
            return;
        }
        auto *port = HAMLIB_RIGPORT(rig);
        // Hamlib treats bare labels as network hosts; this is a logical USB serial path.
        std::strcpy(port->pathname, "/dev/digirig");
        port->parm.serial.rate = 38400;
        port->parm.serial.handshake = RIG_HANDSHAKE_NONE;
        const int64_t started = esp_timer_get_time();
        const int opened = rig_open(rig);
        ESP_LOGI(tag, "rig_open: %lld ms; net heap used=%lld bytes; stack free=%u bytes",
                 (esp_timer_get_time() - started) / 1000,
                 static_cast<long long>(free_before) -
                     static_cast<long long>(heap_caps_get_free_size(MALLOC_CAP_8BIT)),
                 unsigned(uxTaskGetStackHighWaterMark(nullptr)));
        if (check(opened, "rig_open")) {
            const bool ready = cat_server.prepare(rig);
            int64_t next_poll = 0;
            while (ready && !disconnected.load()) {
                cat_server.poll(rig, network_up.load(), network_epoch.load());
                if (esp_timer_get_time() < next_poll) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    continue;
                }
                freq_t frequency = 0;
                rmode_t mode = RIG_MODE_NONE;
                pbwidth_t width = 0;
                const int64_t poll_started = esp_timer_get_time();
                if (!check(rig_get_freq(rig, RIG_VFO_A, &frequency), "rig_get_freq") ||
                    !check(rig_get_mode(rig, RIG_VFO_A, &mode, &width), "rig_get_mode")) {
                    break;
                }
                ESP_LOGI(tag, "K3: %.0f Hz; mode=%s; width=%ld Hz; poll=%lld ms",
                         frequency, rig_strrmode(mode), long(width),
                         (esp_timer_get_time() - poll_started) / 1000);
                next_poll = esp_timer_get_time() + 2000000;
            }
            cat_server.stop(rig);
            check(rig_close(rig), "rig_close");
        }
        check(rig_cleanup(rig), "rig_cleanup");
        hamlib_usb_detach();
        ESP_LOGI(tag, "Session closed; free heap=%u bytes",
                 unsigned(heap_caps_get_free_size(MALLOC_CAP_8BIT)));
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
#endif
