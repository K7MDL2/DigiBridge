#include "hamlib_usb_port.h"

#include <atomic>
#include <climits>
#include <cstring>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

extern "C" {
#include "hamlib/rig.h"
#include "hamlib/port.h"
#include "iofunc.h"
#include "serial.h"
}

namespace {
constexpr const char *tag = "hamlib_port";
StreamBufferHandle_t incoming;
CdcAcmDevice *serial;
std::atomic<bool> connected{false};
std::atomic<bool> overflow{false};

int unsupported(const char *operation)
{
    ESP_LOGE(tag, "%s is not supported by the synchronous USB CAT port", operation);
    return -RIG_ENAVAIL;
}

bool valid(const hamlib_port_t *port)
{
    return port && port->handle == serial && connected.load() && !overflow.load();
}

int read_bytes(hamlib_port_t *port, unsigned char *data, size_t count,
               const char *stops, size_t stop_count, bool flushing = false)
{
    if (!data || !count || count > INT_MAX) {
        ESP_LOGE(tag, "Invalid CAT read buffer");
        return -RIG_EINVAL;
    }
    if (!valid(port)) {
        ESP_LOGE(tag, "CAT read failed: USB disconnected or receive buffer overflowed");
        return -RIG_EIO;
    }
    int retries = port->timeout_retry;
    int64_t deadline = esp_timer_get_time() + port->timeout * 1000LL;
    size_t received = 0;
    while (received < count) {
        if (!valid(port)) {
            ESP_LOGE(tag, "USB CAT input failed during read");
            return -RIG_EIO;
        }
        const int64_t remaining = deadline - esp_timer_get_time();
        if (remaining <= 0) {
            if (retries-- > 0) {
                deadline = esp_timer_get_time() + port->timeout * 1000LL;
                continue;
            }
            if (!flushing) {
                ESP_LOGW(tag, "CAT read timed out after %u bytes", unsigned(received));
            }
            return -RIG_ETIMEOUT;
        }
        TickType_t wait = pdMS_TO_TICKS(
            static_cast<uint32_t>(remaining > 20000 ? 20 : (remaining + 999) / 1000));
        if (wait == 0) {
            wait = 1;
        }
        if (xStreamBufferReceive(incoming, data + received, 1, wait) != 1) {
            continue;
        }
        const unsigned char byte = data[received++];
        if (stops && std::memchr(stops, byte, stop_count)) {
            break;
        }
    }
    if (stops && stop_count && !std::memchr(stops, data[received - 1], stop_count)) {
        ESP_LOGE(tag, "CAT response exceeded receive buffer without a terminator");
        return -RIG_EPROTO;
    }
    return static_cast<int>(received);
}
}

bool hamlib_usb_receive(const uint8_t *data, size_t length, void *)
{
    if (connected.load() && !overflow.load() &&
        xStreamBufferSend(incoming, data, length, 0) != length) {
        overflow.store(true);
        ESP_LOGE(tag, "USB CAT receive buffer overflow; invalidating port");
    }
    return true;
}

esp_err_t hamlib_usb_attach(CdcAcmDevice *device)
{
    if (!device) {
        ESP_LOGE(tag, "Cannot attach a null USB CAT device");
        return ESP_ERR_INVALID_ARG;
    }
    if (!incoming) {
        incoming = xStreamBufferCreate(4096, 1);
        if (!incoming) {
            ESP_LOGE(tag, "Cannot allocate USB CAT receive buffer");
            return ESP_ERR_NO_MEM;
        }
    }
    if (xStreamBufferReset(incoming) != pdPASS) {
        ESP_LOGE(tag, "Cannot reset USB CAT receive buffer");
        return ESP_ERR_INVALID_STATE;
    }
    serial = device;
    overflow.store(false);
    connected.store(true);
    return ESP_OK;
}

void hamlib_usb_detach()
{
    connected.store(false);
}

extern "C" {
int port_open(hamlib_port_t *port)
{
    if (!port) {
        ESP_LOGE(tag, "Cannot open a null CAT port");
        return -RIG_EINVAL;
    }
    if (port->type.rig != RIG_PORT_SERIAL) {
        ESP_LOGE(tag, "USB CAT requires a serial port; got type %d for %s",
                 int(port->type.rig), port->pathname);
        return -RIG_ENAVAIL;
    }
    if (!connected.load()) {
        ESP_LOGE(tag, "Cannot open CAT port: USB serial device is not attached");
        return -RIG_EIO;
    }
    port->handle = serial;
    port->fd = -1;
    return serial_setup(port);
}

int port_close(hamlib_port_t *port, rig_port_t)
{
    if (!port) {
        ESP_LOGE(tag, "Cannot close a null CAT port");
        return -RIG_EINVAL;
    }
    port->handle = nullptr;
    port->fd = -1;
    return RIG_OK;
}

int serial_setup(hamlib_port_t *port)
{
    if (!valid(port)) {
        ESP_LOGE(tag, "Cannot configure disconnected USB CAT port");
        return -RIG_EIO;
    }
    const auto &settings = port->parm.serial;
    if (settings.rate <= 0 || port->timeout <= 0 || port->timeout_retry < 0 ||
        port->write_delay < 0 || port->post_write_delay < 0) {
        ESP_LOGE(tag, "Invalid USB CAT baud, timeout, retries, or write delay");
        return -RIG_ECONF;
    }
    if (settings.data_bits != 8 || settings.stop_bits != 1 ||
        settings.parity != RIG_PARITY_NONE || settings.handshake != RIG_HANDSHAKE_NONE) {
        return unsupported("serial format other than 8N1 without flow control");
    }
    cdc_acm_line_coding_t coding = {};
    coding.dwDTERate = settings.rate;
    coding.bDataBits = 8;
    esp_err_t err = serial->line_coding_set(&coding);
    if (err == ESP_OK) {
        err = serial->set_control_line_state(false, false);
    }
    if (err != ESP_OK) {
        ESP_LOGE(tag, "USB serial setup failed: %s", esp_err_to_name(err));
        return -RIG_EIO;
    }
    return RIG_OK;
}

int serial_flush(hamlib_port_t *port)
{
    if (!valid(port)) {
        ESP_LOGE(tag, "Cannot flush disconnected USB CAT port");
        return -RIG_EIO;
    }
    unsigned char discard[128];
    while (xStreamBufferReceive(incoming, discard, sizeof(discard), 0)) {}
    return RIG_OK;
}

int write_block(hamlib_port_t *port, const unsigned char *data, size_t count)
{
    if (!valid(port)) {
        ESP_LOGE(tag, "CAT write failed: USB disconnected or receive buffer overflowed");
        return -RIG_EIO;
    }
    if (!data || !count || count > INT_MAX) {
        ESP_LOGE(tag, "Invalid CAT write buffer");
        return -RIG_EINVAL;
    }
    uint8_t command[512];
    if (count > sizeof(command)) {
        return unsupported("CAT write larger than 512 bytes");
    }
    std::memcpy(command, data, count);
    const size_t chunk = port->write_delay > 0 ? 1 : count;
    for (size_t offset = 0; offset < count; offset += chunk) {
        const esp_err_t err = serial->tx_blocking(command + offset, chunk, port->timeout);
        if (err != ESP_OK) {
            ESP_LOGE(tag, "CAT USB write failed: %s", esp_err_to_name(err));
            return err == ESP_ERR_TIMEOUT ? -RIG_ETIMEOUT : -RIG_EIO;
        }
        if (port->write_delay > 0) {
            vTaskDelay(pdMS_TO_TICKS(port->write_delay) + 1);
        }
    }
    if (port->post_write_delay > 0) {
        vTaskDelay(pdMS_TO_TICKS(port->post_write_delay) + 1);
    }
    return RIG_OK;
}

int write_block_sensitive(hamlib_port_t *port, const unsigned char *data, size_t count)
{
    return write_block(port, data, count);
}

int read_block(hamlib_port_t *port, unsigned char *data, size_t count)
{
    return read_bytes(port, data, count, nullptr, 0);
}

int read_block_direct(hamlib_port_t *port, unsigned char *data, size_t count)
{
    return read_block(port, data, count);
}

int read_string(hamlib_port_t *port, unsigned char *data, size_t capacity,
                const char *stops, int stop_count, int flush, int)
{
    if (!data || capacity < 2 || stop_count < 0 || (!stops && stop_count)) {
        ESP_LOGE(tag, "Invalid CAT string read");
        return -RIG_EINVAL;
    }
    const int result = read_bytes(port, data, capacity - 1, stops, stop_count, flush != 0);
    data[result > 0 ? result : 0] = '\0';
    return result;
}

int read_string_direct(hamlib_port_t *port, unsigned char *data, size_t capacity,
                       const char *stops, int stop_count, int flush, int expected)
{
    return read_string(port, data, capacity, stops, stop_count, flush, expected);
}

int serial_open(hamlib_port_t *port) { return port_open(port); }
int ser_open(hamlib_port_t *port) { return port_open(port); }
int ser_close(hamlib_port_t *port) { return port_close(port, RIG_PORT_SERIAL); }
int ser_set_rts(hamlib_port_t *, int) { return unsupported("RTS control"); }
int ser_set_dtr(hamlib_port_t *, int) { return unsupported("DTR control"); }
int ser_set_brk(const hamlib_port_t *, int) { return unsupported("serial break"); }
int ser_get_rts(hamlib_port_t *, int *) { return unsupported("RTS read"); }
int ser_get_dtr(hamlib_port_t *, int *) { return unsupported("DTR read"); }
int ser_get_cts(hamlib_port_t *, int *) { return unsupported("CTS read"); }
int ser_get_dsr(hamlib_port_t *, int *) { return unsupported("DSR read"); }
int ser_get_car(hamlib_port_t *, int *) { return unsupported("carrier read"); }
int port_prepare_async(hamlib_port_t *) { return unsupported("asynchronous CAT"); }
void port_cleanup_async(hamlib_port_t *) {}
int port_async_is_prepared(const hamlib_port_t *) { return 0; }
int port_flush_sync_pipes(hamlib_port_t *) { return unsupported("CAT pipe flush"); }
int write_block_sync(hamlib_port_t *, const unsigned char *, size_t) { return unsupported("CAT pipe write"); }
int write_block_sync_error(hamlib_port_t *, const unsigned char *, size_t) { return unsupported("CAT error pipe write"); }
}
