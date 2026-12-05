#include "sdkconfig.h"
#include "audio_capture.h"

#if CONFIG_DIGIBRIDGE_AUDIO_RX_TEST
#include <cinttypes>
#include <cstdint>
#include <atomic>
#include <cstring>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usb/uac_host.h"
#if CONFIG_DIGIBRIDGE_TCI_RX
#include "tci_rx.h"
#endif

static const char *TAG = "audio_test";
#if CONFIG_DIGIBRIDGE_UAC_PRIORITY_TEST
static constexpr size_t uac_event_task_priority = CONFIG_DIGIBRIDGE_UAC_TEST_PRIORITY;
#else
static constexpr size_t uac_event_task_priority = 5;
#endif
static_assert(uac_event_task_priority > 0 && uac_event_task_priority < configMAX_PRIORITIES);
static QueueHandle_t events;
#if CONFIG_DIGIBRIDGE_AUDIO_TX_SILENCE_TEST || CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
static QueueHandle_t output_events;
#endif
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
struct TxPacket {
    uint32_t epoch;
    size_t length;
    uint8_t pcm[3840];
};
static QueueHandle_t tx_packets;
static std::atomic<bool> output_ready{false};
static std::atomic<uint32_t> output_refill_events{0};
#endif

bool audio_tx_ready()
{
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    return output_ready.load();
#else
    return false;
#endif
}

void audio_tx_flush()
{
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    if (tx_packets) {
        xQueueReset(tx_packets);
    }
#endif
}

esp_err_t audio_tx_enqueue(const uint8_t *pcm, size_t length, uint32_t epoch)
{
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    if (!pcm || !length || (length % 4) || length > 8192) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!output_ready.load() || !tx_packets || epoch != tci_tx_generation()) {
        return ESP_ERR_INVALID_STATE;
    }
    static TxPacket packet;
    packet.epoch = epoch;
    for (size_t offset = 0; offset < length; offset += packet.length) {
        if (epoch != tci_tx_generation()) {
            return ESP_ERR_INVALID_STATE;
        }
        packet.length = length - offset;
        if (packet.length > sizeof(packet.pcm)) {
            packet.length = sizeof(packet.pcm);
        }
        std::memcpy(packet.pcm, pcm + offset, packet.length);
        if (xQueueSend(tx_packets, &packet, pdMS_TO_TICKS(100)) != pdTRUE) {
            return ESP_ERR_TIMEOUT;
        }
    }
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

struct AudioEvent {
    bool connected;
    uint8_t address;
    uint8_t interface_number;
    uac_host_device_handle_t handle;
    uac_host_device_event_t event;
};

static void on_driver_event(uint8_t address, uint8_t interface_number,
                            uac_host_driver_event_t event, void *)
{
    AudioEvent message = {};
    message.connected = true;
    message.address = address;
    message.interface_number = interface_number;
    QueueHandle_t destination = nullptr;
    if (event == UAC_HOST_DRIVER_EVENT_RX_CONNECTED) {
        destination = events;
    }
#if CONFIG_DIGIBRIDGE_AUDIO_TX_SILENCE_TEST || CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    else if (event == UAC_HOST_DRIVER_EVENT_TX_CONNECTED) {
        destination = output_events;
    }
#endif
    if (destination && xQueueSend(destination, &message, 0) != pdTRUE) {
        ESP_LOGE(TAG, "Audio connection event queue full");
    }
}

static void on_device_event(uac_host_device_handle_t handle,
                            uac_host_device_event_t event, void *arg)
{
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    if (event == UAC_HOST_DEVICE_EVENT_TX_DONE && arg == output_events) {
        output_refill_events.fetch_add(1);
        return;
    }
#endif
    if (event != UAC_HOST_DRIVER_EVENT_DISCONNECTED &&
        event != UAC_HOST_DEVICE_EVENT_TRANSFER_ERROR) {
        return;
    }
    AudioEvent message = {};
    message.handle = handle;
    message.event = event;
    if (xQueueSend(static_cast<QueueHandle_t>(arg), &message, 0) != pdTRUE) {
        ESP_LOGE(TAG, "Audio device event queue full");
    }
}

static esp_err_t open_audio(const AudioEvent &event, unsigned channels,
                            QueueHandle_t destination, uac_host_device_handle_t *device)
{
    uac_host_device_config_t config = {};
    config.addr = event.address;
    config.iface_num = event.interface_number;
    config.buffer_size = 19200;
    config.buffer_threshold = 4800;
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    if (channels == 2) {
        config.buffer_size = 12288;
        config.buffer_threshold = 3840;
    }
#endif
    config.callback = on_device_event;
    config.callback_arg = destination;
    esp_err_t err = uac_host_device_open(&config, device);
    if (err != ESP_OK) {
        return err;
    }
    uac_host_dev_info_t info = {};
    uac_host_dev_alt_param_t format = {};
    err = uac_host_get_device_info(*device, &info);
    if (err == ESP_OK && (info.VID != 0x0d8c || (info.PID != 0x013c && info.PID != 0x0012))) {
        ESP_LOGW(TAG, "Ignoring unrelated audio device %04x:%04x", info.VID, info.PID);
        err = ESP_ERR_NOT_SUPPORTED;
    }
    if (err == ESP_OK) {
        err = uac_host_get_device_alt_param(*device, 1, &format);
    }
    bool supports_48k = false;
    if (err == ESP_OK) {
        if (format.sample_freq_type == 0) {
            supports_48k = format.sample_freq_lower <= 48000 && format.sample_freq_upper >= 48000;
        } else {
            for (unsigned i = 0; i < format.sample_freq_type && i < UAC_FREQ_NUM_MAX; ++i) {
                supports_48k |= format.sample_freq[i] == 48000;
            }
        }
        if (format.format != 1 || format.channels != channels || format.subframe_size != 2 ||
            format.bit_resolution != 16 || !supports_48k) {
            err = ESP_ERR_NOT_SUPPORTED;
        }
    }
    if (err == ESP_OK) {
        uac_host_stream_config_t stream = {};
        stream.channels = channels;
        stream.bit_resolution = 16;
        stream.sample_freq = 48000;
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
        if (channels == 2) {
            stream.flags = FLAG_STREAM_SUSPEND_AFTER_START;
        }
#endif
        err = uac_host_device_start(*device, &stream);
    }
    return err;
}

static void close_audio(uac_host_device_handle_t device)
{
    if (device) {
        esp_err_t err = uac_host_device_close(device);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Cannot close audio interface: %s", esp_err_to_name(err));
        }
    }
}

static void capture_audio(const AudioEvent &event)
{
    uac_host_device_handle_t device = nullptr;
    esp_err_t err = open_audio(event, 1, events, &device);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Cannot start 48 kHz mono input: %s", esp_err_to_name(err));
    } else {
#if CONFIG_DIGIBRIDGE_TCI_SYNTHETIC_TEST
        ESP_LOGI(TAG, "Capturing and discarding USB input during synthetic TCI test");
#elif CONFIG_DIGIBRIDGE_TCI_RX
        ESP_LOGI(TAG, "Streaming 48000 Hz mono input to TCI when subscribed");
#else
        ESP_LOGI(TAG, "Capturing 10 seconds: 48000 Hz, mono, 16-bit");
#endif
        uint8_t buffer[1920];
        uint64_t total = 0;
        uint32_t peak = 0;
        uint32_t timeouts = 0;
        const int64_t start = esp_timer_get_time();
        const int64_t report_interval =
#if CONFIG_DIGIBRIDGE_TCI_RX
            10000000;
#else
            1000000;
#endif
        int64_t next_report = start + report_interval;
        while (
#if CONFIG_DIGIBRIDGE_TCI_RX
            true
#else
            esp_timer_get_time() - start < 10000000
#endif
        ) {
            AudioEvent pending = {};
            if (xQueueReceive(events, &pending, 0) == pdTRUE) {
                if (!pending.connected && pending.handle == device) {
                    ESP_LOGE(TAG, "Audio %s", pending.event == UAC_HOST_DRIVER_EVENT_DISCONNECTED ?
                             "disconnected" : "transfer error");
                    break;
                }
                ESP_LOGW(TAG, "Unexpected audio event during capture");
            }
            uint32_t count = 0;
            err = uac_host_device_read(device, buffer, sizeof(buffer), &count, pdMS_TO_TICKS(40));
            if (err == ESP_ERR_TIMEOUT) {
                ++timeouts;
            } else if (err != ESP_OK) {
                ESP_LOGE(TAG, "Audio read failed: %s", esp_err_to_name(err));
                break;
            } else {
                total += count;
                if ((count & 1) != 0) {
                    ESP_LOGE(TAG, "Audio read returned an incomplete sample");
                    break;
                }
#if CONFIG_DIGIBRIDGE_TCI_RX && !CONFIG_DIGIBRIDGE_TCI_SYNTHETIC_TEST
                tci_rx_audio(buffer, count);
#endif
                for (uint32_t i = 0; i < count; i += 2) {
                    const int32_t sample = static_cast<int16_t>(
                        static_cast<uint16_t>(buffer[i]) | (static_cast<uint16_t>(buffer[i + 1]) << 8));
                    const uint32_t magnitude = sample < 0 ? -sample : sample;
                    if (magnitude > peak) {
                        peak = magnitude;
                    }
                }
            }
            if (esp_timer_get_time() >= next_report) {
                ESP_LOGI(TAG, "Captured %" PRIu64 " bytes; peak=%" PRIu32 "; timeouts=%" PRIu32,
                         total, peak, timeouts);
                next_report += report_interval;
            }
        }
        const int64_t elapsed = esp_timer_get_time() - start;
        ESP_LOGI(TAG, "Capture ended: %" PRIu64 " bytes in %" PRId64 " ms; peak=%" PRIu32
                 "; timeouts=%" PRIu32, total, elapsed / 1000, peak, timeouts);
    }
    close_audio(device);
}

#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
static void output_task(void *)
{
    static TxPacket packet;
    uint8_t silence[3840] = {};
    for (;;) {
        AudioEvent event = {};
        if (xQueueReceive(output_events, &event, portMAX_DELAY) != pdTRUE || !event.connected) {
            continue;
        }
        uac_host_device_handle_t device = nullptr;
        esp_err_t err = open_audio(event, 2, output_events, &device);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Cannot prepare 48 kHz stereo output: %s", esp_err_to_name(err));
            close_audio(device);
            continue;
        }
        output_ready.store(true);
        tci_audio_status();
        ESP_LOGI(TAG, "TCI transmit output ready: 48000 Hz stereo PCM16");
        bool active = false;
        uint32_t epoch = 0;
        uint64_t total = 0;
        uint64_t network_total = 0;
        uint32_t underruns = 0;
        uint32_t startup_underruns = 0;
        uint32_t buffered_waits = 0;
        uint32_t refill_event = 0;
        int64_t priming_at = 0;
        int64_t started_at = 0;
        int64_t last_network_at = 0;
        int64_t report_at = esp_timer_get_time() + 10000000;
        for (;;) {
            AudioEvent pending = {};
            if (xQueueReceive(output_events, &pending, 0) == pdTRUE) {
                if (!pending.connected && pending.handle == device) {
                    ESP_LOGE(TAG, "TCI output %s",
                             pending.event == UAC_HOST_DRIVER_EVENT_DISCONNECTED ?
                             "disconnected" : "transfer error");
                    break;
                }
                ESP_LOGW(TAG, "Unexpected TCI output event");
            }
            if (active && (!tci_tx_active() || epoch != tci_tx_generation())) {
                err = uac_host_device_suspend(device);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Cannot flush/suspend TCI output: %s", esp_err_to_name(err));
                    break;
                }
                active = false;
                ESP_LOGI(TAG, "TCI output accepted %" PRIu64 " bytes (network=%" PRIu64
                         "); underruns=%" PRIu32 " startup=%" PRIu32 " stream=%" PRIu32
                         " buffered_waits=%" PRIu32 " uac_priority=%zu",
                         total, network_total, underruns, startup_underruns,
                         underruns - startup_underruns, buffered_waits, uac_event_task_priority);
                ESP_LOGI(TAG, "TCI output suspended; queued USB audio flushed");
            }
            if (!tci_tx_active()) {
                priming_at = 0;
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            if (!active) {
                if (!priming_at || epoch != tci_tx_generation()) {
                    epoch = tci_tx_generation();
                    priming_at = esp_timer_get_time();
                }
                tci_tx_request_audio();
                const UBaseType_t queued = uxQueueMessagesWaiting(tx_packets);
                if (!queued || (queued < tci_tx_packet_slots &&
                                esp_timer_get_time() - priming_at < 200000)) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    continue;
                }
                if (!tci_tx_active() || epoch != tci_tx_generation()) {
                    continue;
                }
                err = uac_host_device_resume(device);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Cannot resume TCI output: %s", esp_err_to_name(err));
                    break;
                }
                active = true;
                total = 0;
                network_total = 0;
                underruns = 0;
                startup_underruns = 0;
                buffered_waits = 0;
                started_at = priming_at;
                last_network_at = 0;
                report_at = esp_timer_get_time() + 10000000;
                ESP_LOGI(TAG, "TCI output prebuffered %u blocks at=%" PRId64 " ms",
                         static_cast<unsigned>(queued),
                         (esp_timer_get_time() - priming_at) / 1000);
            }
            tci_tx_request_audio();
            const bool received = xQueueReceive(tx_packets, &packet, pdMS_TO_TICKS(10)) == pdTRUE;
            if (!tci_tx_active() || epoch != tci_tx_generation()) {
                continue;
            }
            if (received && packet.epoch != epoch) {
                continue;
            }
            if (!received && output_refill_events.load() == refill_event) {
                ++buffered_waits;
                continue;
            }
            if (!received) {
                ++underruns;
                if (!network_total) {
                    ++startup_underruns;
                }
                if (underruns <= 10 || underruns % 25 == 0) {
                    const int64_t now = esp_timer_get_time();
                    ESP_LOGW(TAG, "TCI output underrun=%" PRIu32 " %s at=%" PRId64
                             " ms since_audio=%" PRId64 " ms network=%" PRIu64 " bytes",
                             underruns, network_total ? "stream" : "startup",
                             (now - started_at) / 1000,
                             (now - (last_network_at ? last_network_at : started_at)) / 1000,
                             network_total);
                }
            }
            uint8_t *pcm = received ? packet.pcm : silence;
            const size_t length = received ? packet.length : sizeof(silence);
            // Preserve low-buffer notifications raised during the write itself.
            refill_event = output_refill_events.load();
            err = uac_host_device_write(device, pcm, length, pdMS_TO_TICKS(100));
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "TCI output write failed: %s", esp_err_to_name(err));
                break;
            }
            total += length;
            if (received) {
                last_network_at = esp_timer_get_time();
                if (!network_total) {
                    ESP_LOGI(TAG, "TCI first network audio accepted at=%" PRId64 " ms",
                             (last_network_at - started_at) / 1000);
                }
                network_total += length;
                tci_tx_audio_consumed(static_cast<uint32_t>(length / 4), epoch);
            }
            if (esp_timer_get_time() >= report_at) {
                ESP_LOGI(TAG, "TCI output accepted %" PRIu64 " bytes (network=%" PRIu64
                         "); underruns=%" PRIu32 " startup=%" PRIu32 " stream=%" PRIu32
                         " buffered_waits=%" PRIu32,
                         total, network_total, underruns, startup_underruns,
                         underruns - startup_underruns, buffered_waits);
                report_at += 10000000;
            }
        }
        output_ready.store(false);
        tci_stop_tx();
        tci_audio_status();
        close_audio(device);
    }
}
#elif CONFIG_DIGIBRIDGE_AUDIO_TX_SILENCE_TEST
static void output_task(void *)
{
    for (;;) {
        AudioEvent event = {};
        if (xQueueReceive(output_events, &event, portMAX_DELAY) != pdTRUE || !event.connected) {
            continue;
        }
        uac_host_device_handle_t device = nullptr;
        esp_err_t err = open_audio(event, 2, output_events, &device);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Cannot start 48 kHz stereo output: %s", esp_err_to_name(err));
            close_audio(device);
            continue;
        }
        ESP_LOGI(TAG, "Sending silent 48000 Hz stereo audio for 10 seconds");
        uint8_t silence[3840] = {};
        uint64_t total = 0;
        const int64_t start = esp_timer_get_time();
        int64_t next_report = start + 1000000;
        while (esp_timer_get_time() - start < 10000000) {
            AudioEvent pending = {};
            if (xQueueReceive(output_events, &pending, 0) == pdTRUE) {
                if (!pending.connected && pending.handle == device) {
                    ESP_LOGE(TAG, "Audio output %s", pending.event == UAC_HOST_DRIVER_EVENT_DISCONNECTED ?
                             "disconnected" : "transfer error");
                    break;
                }
                ESP_LOGW(TAG, "Unexpected audio output event");
            }
            err = uac_host_device_write(device, silence, sizeof(silence), pdMS_TO_TICKS(100));
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Audio output write failed: %s", esp_err_to_name(err));
                break;
            }
            total += sizeof(silence);
            if (esp_timer_get_time() >= next_report) {
                ESP_LOGI(TAG, "Output accepted %" PRIu64 " silent bytes", total);
                next_report += 1000000;
            }
        }
        const int64_t elapsed = esp_timer_get_time() - start;
        ESP_LOGI(TAG, "Output ended: %" PRIu64 " silent bytes accepted in %" PRId64 " ms",
                 total, elapsed / 1000);
        close_audio(device);
    }
}
#endif

static void audio_task(void *)
{
    for (;;) {
        AudioEvent event = {};
        if (xQueueReceive(events, &event, portMAX_DELAY) == pdTRUE && event.connected) {
            capture_audio(event);
        }
    }
}

esp_err_t start_audio_capture_diagnostic()
{
    events = xQueueCreate(8, sizeof(AudioEvent));
    if (!events) {
        return ESP_ERR_NO_MEM;
    }
    TaskHandle_t capture_task = nullptr;
    if (xTaskCreate(audio_task, "audio_capture", 6144, nullptr, 5, &capture_task) != pdPASS) {
        vQueueDelete(events);
        return ESP_ERR_NO_MEM;
    }
#if CONFIG_DIGIBRIDGE_AUDIO_TX_SILENCE_TEST || CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    output_events = xQueueCreate(8, sizeof(AudioEvent));
    if (!output_events) {
        vTaskDelete(capture_task);
        vQueueDelete(events);
        return ESP_ERR_NO_MEM;
    }
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
    tx_packets = xQueueCreate(tci_tx_packet_slots, sizeof(TxPacket));
    if (!tx_packets) {
        vTaskDelete(capture_task);
        vQueueDelete(output_events);
        vQueueDelete(events);
        return ESP_ERR_NO_MEM;
    }
#endif
    TaskHandle_t playback_task = nullptr;
    if (xTaskCreate(output_task, "audio_output", 6144, nullptr, 5, &playback_task) != pdPASS) {
        vTaskDelete(capture_task);
        vQueueDelete(output_events);
        vQueueDelete(events);
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
        vQueueDelete(tx_packets);
#endif
        return ESP_ERR_NO_MEM;
    }
#endif
    uac_host_driver_config_t config = {};
    config.create_background_task = true;
    config.task_priority = uac_event_task_priority;
    config.stack_size = 4096;
    config.core_id = tskNO_AFFINITY;
    config.callback = on_driver_event;
    esp_err_t err = uac_host_install(&config);
    if (err != ESP_OK) {
        vTaskDelete(capture_task);
#if CONFIG_DIGIBRIDGE_AUDIO_TX_SILENCE_TEST || CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
        vTaskDelete(playback_task);
        vQueueDelete(output_events);
#if CONFIG_DIGIBRIDGE_TCI_TX_AUDIO
        vQueueDelete(tx_packets);
#endif
#endif
        vQueueDelete(events);
    }
    return err;
}
#endif
