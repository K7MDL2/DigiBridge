#include <algorithm>
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

// Model only the USB/RTOS boundary; compile the actual transport below.
using esp_err_t = int;
constexpr int ESP_OK = 0, ESP_ERR_TIMEOUT = 1, ESP_ERR_NO_MEM = 2,
              ESP_ERR_INVALID_ARG = 3, ESP_ERR_INVALID_STATE = 4;
constexpr int RIG_OK = 0, RIG_EINVAL = 1, RIG_ECONF = 2, RIG_ETIMEOUT = 5,
              RIG_EIO = 6, RIG_EPROTO = 8, RIG_ENAVAIL = 11;
using rig_port_t = int;
constexpr int RIG_PORT_SERIAL = 1, RIG_PORT_NETWORK = 2,
              RIG_PARITY_NONE = 0, RIG_HANDSHAKE_NONE = 0;
struct hamlib_port_t {
    char pathname[128] = {};
    void *handle = nullptr;
    int fd = -1;
    struct { int rig = RIG_PORT_SERIAL; } type;
    struct {
        struct {
            int rate = 38400, data_bits = 8, stop_bits = 1;
            int parity = RIG_PARITY_NONE, handshake = RIG_HANDSHAKE_NONE;
        } serial;
    } parm;
    int timeout = 40, timeout_retry = 0, write_delay = 0, post_write_delay = 0;
};
struct cdc_acm_line_coding_t {
    uint32_t dwDTERate = 0;
    uint8_t bCharFormat = 0, bParityType = 0, bDataBits = 0;
};
struct CdcAcmDevice {
    std::string written;
    std::vector<size_t> chunks;
    esp_err_t result = ESP_OK;
    esp_err_t line_coding_set(cdc_acm_line_coding_t *) { return result; }
    esp_err_t set_control_line_state(bool, bool) { return result; }
    esp_err_t tx_blocking(uint8_t *data, size_t count, int) {
        if (result != ESP_OK) { return result; }
        written.append(reinterpret_cast<char *>(data), count);
        chunks.push_back(count);
        return ESP_OK;
    }
};
const char *esp_err_to_name(esp_err_t) { return "test error"; }
void test_log(const char *, const char *, ...) {}
#define ESP_LOGE(...) test_log(__VA_ARGS__)
#define ESP_LOGW(...) test_log(__VA_ARGS__)
using TickType_t = uint32_t;
constexpr int pdPASS = 1;
#define pdMS_TO_TICKS(ms) ((ms) / 10)
static int64_t now_us = 0;
int64_t esp_timer_get_time() { return now_us; }
void vTaskDelay(TickType_t ticks) { now_us += ticks * 10000; }
struct Buffer { std::deque<uint8_t> bytes; size_t capacity; };
using StreamBufferHandle_t = Buffer *;
StreamBufferHandle_t xStreamBufferCreate(size_t capacity, int) {
    static Buffer buffer;
    buffer.capacity = capacity;
    return &buffer;
}
int xStreamBufferReset(StreamBufferHandle_t buffer) { buffer->bytes.clear(); return pdPASS; }
size_t xStreamBufferSend(StreamBufferHandle_t buffer, const void *data, size_t count, int) {
    count = std::min(count, buffer->capacity - buffer->bytes.size());
    const auto *bytes = static_cast<const uint8_t *>(data);
    buffer->bytes.insert(buffer->bytes.end(), bytes, bytes + count);
    return count;
}
size_t xStreamBufferReceive(StreamBufferHandle_t buffer, void *data, size_t count, TickType_t wait) {
    count = std::min(count, buffer->bytes.size());
    for (size_t i = 0; i < count; ++i) {
        static_cast<uint8_t *>(data)[i] = buffer->bytes.front();
        buffer->bytes.pop_front();
    }
    if (!count) { now_us += wait * 10000; }
    return count;
}
extern "C" int serial_setup(hamlib_port_t *);
#include "components/hamlib/usb_port.cpp"
#include "hamlib_path_test.h"

static void receive(const char *text)
{
    hamlib_usb_receive(reinterpret_cast<const uint8_t *>(text), std::strlen(text), nullptr);
}

int main()
{
    CdcAcmDevice device;
    hamlib_port_t port;
    configure_path(&port);
    char host[256], service[6];
    assert(parse_hoststr(port.pathname, sizeof(port.pathname), host, service) == -RIG_EINVAL);
    assert(port_open(nullptr) == -RIG_EINVAL);
    assert(port_open(&port) == -RIG_EIO);
    assert(hamlib_usb_attach(nullptr) == ESP_ERR_INVALID_ARG);
    assert(hamlib_usb_attach(&device) == ESP_OK);
    port.type.rig = RIG_PORT_NETWORK;
    assert(port_open(&port) == -RIG_ENAVAIL);
    port.type.rig = RIG_PORT_SERIAL;
    assert(port_open(&port) == RIG_OK);

    const uint8_t query[] = {'F', 'A', ';'};
    assert(write_block(&port, query, sizeof(query)) == RIG_OK);
    assert(device.written == "FA;" && device.chunks.size() == 1);
    port.write_delay = 2;
    assert(write_block_sensitive(&port, query, sizeof(query)) == RIG_OK);
    assert(device.chunks.size() == 4 && now_us >= 6000);
    port.write_delay = 0;
    device.result = ESP_ERR_TIMEOUT;
    assert(write_block(&port, query, sizeof(query)) == -RIG_ETIMEOUT);
    device.result = ESP_OK;

    unsigned char reply[32];
    receive("FA00014074000;MD2;");
    assert(read_string(&port, reply, sizeof(reply), ";", 1, 0, 1) == 14);
    assert(std::strcmp(reinterpret_cast<char *>(reply), "FA00014074000;") == 0);
    assert(read_string(&port, reply, sizeof(reply), ";", 1, 0, 1) == 4);
    assert(std::strcmp(reinterpret_cast<char *>(reply), "MD2;") == 0);
    assert(read_string(&port, nullptr, sizeof(reply), ";", 1, 0, 1) == -RIG_EINVAL);
    assert(read_string(&port, reply, 1, ";", 1, 0, 1) == -RIG_EINVAL);

    receive("FA12");
    const int64_t started = now_us;
    assert(read_string(&port, reply, sizeof(reply), ";", 1, 0, 1) == -RIG_ETIMEOUT);
    assert(now_us - started >= port.timeout * 1000 && now_us - started < 60000);
    port.timeout_retry = 1;
    const int64_t retry_started = now_us;
    assert(read_block(&port, reply, 1) == -RIG_ETIMEOUT);
    assert(now_us - retry_started == 80000);
    port.timeout_retry = 0;
    receive("TOOLONG;");
    assert(read_string(&port, reply, 4, ";", 1, 0, 1) == -RIG_EPROTO);
    assert(serial_flush(&port) == RIG_OK);
    receive("XY");
    assert(read_block_direct(&port, reply, 2) == 2 && reply[0] == 'X' && reply[1] == 'Y');

    std::vector<uint8_t> flood(4097, 'X');
    hamlib_usb_receive(flood.data(), flood.size(), nullptr);
    assert(read_block(&port, reply, 1) == -RIG_EIO);
    assert(write_block(&port, query, sizeof(query)) == -RIG_EIO);
    hamlib_usb_detach();
    assert(read_block(&port, reply, 1) == -RIG_EIO);
    assert(hamlib_usb_attach(&device) == ESP_OK && port_open(&port) == RIG_OK);
    receive("MD1;");
    assert(read_string_direct(&port, reply, sizeof(reply), ";", 1, 0, 1) == 4);
    assert(std::strcmp(reinterpret_cast<char *>(reply), "MD1;") == 0);
    hamlib_usb_detach();
    assert(port_close(&port, RIG_PORT_SERIAL) == RIG_OK);
    std::puts("Hamlib USB transport: serial path detection, writes, framing, timeouts, overflow and reconnect passed");
}
