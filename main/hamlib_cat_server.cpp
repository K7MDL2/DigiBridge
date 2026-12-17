#include "sdkconfig.h"

#if CONFIG_DIGIBRIDGE_HAMLIB_SPIKE
#include "hamlib_cat_server.h"
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
#include "hamlib_rx_stream.h"
#endif
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
#include "hamlib_tx_stream.h"
#endif

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

namespace {
constexpr const char *tag = "hamlib_cat";
bool nonblocking(int socket)
{
    const int flags = fcntl(socket, F_GETFL, 0);
    if (flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0) {
        return true;
    }
    ESP_LOGE(tag, "Cannot configure nonblocking socket: errno=%d", errno);
    return false;
}

void close_socket(int socket)
{
    if (socket >= 0 && close(socket) != 0) {
        ESP_LOGE(tag, "Socket close failed: errno=%d", errno);
    }
}

bool would_block()
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

bool frequency_write(const char *line)
{
    if (*line == '+') {
        ++line;
    }
    line += strspn(line, " \t\r");
    if (*line == '\\') {
        ++line;
    }
    const size_t length = strcspn(line, " \t\r");
    return (length == 1 && (*line == 'F' || *line == 'I' || *line == 'K')) ||
           (length == strlen("set_freq") && !strncmp(line, "set_freq", length)) ||
           (length == strlen("set_split_freq") && !strncmp(line, "set_split_freq", length)) ||
           (length == strlen("set_split_freq_mode") && !strncmp(line, "set_split_freq_mode", length));
}

bool rf_power_query(const char *line)
{
    if (*line == '+') {
        ++line;
    }
    line += strspn(line, " \t\r");
    if (*line == '\\') {
        ++line;
    }
    const size_t command_length = strcspn(line, " \t\r");
    const bool getter = (command_length == 1 && *line == 'l') ||
                        (command_length == strlen("get_level") &&
                         !strncmp(line, "get_level", command_length));
    line += command_length;
    line += strspn(line, " \t\r");
    const size_t argument_length = strcspn(line, " \t\r");
    return getter && argument_length == strlen("RFPOWER_METER_WATTS") &&
           !strncmp(line, "RFPOWER_METER_WATTS", argument_length) &&
           line[argument_length + strspn(line + argument_length, " \t\r")] == '\0';
}
}

HamlibCatServer::HamlibCatServer()
#if CONFIG_DIGIBRIDGE_HAMLIB_CAT_PTT
    : ptt(true)
#endif
{}

bool HamlibCatServer::prepare(RIG *rig)
{
    if (!ptt.enabled()) {
        return true;
    }
    const int result = ptt.set(rig, RIG_PTT_OFF, esp_timer_get_time());
    if (result != RIG_OK) {
        ESP_LOGE(tag, "Startup RX not confirmed (%d); TX locked until reboot", result);
        return false;
    }
    ESP_LOGW(tag, "Bench CAT PTT: 180s TX deadline; safety trips lock TX until reboot; inhibit RF");
    return true;
}

void HamlibCatServer::close_client(RIG *rig)
{
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
    hamlib_transmit_stream().set_ptt_state(false, esp_timer_get_time());
    hamlib_transmit_stream().close();
#endif
    if (ptt.active() && esp_timer_get_time() >= ptt_retry_at) {
        ESP_LOGE(tag, "PTT session lost/faulted: forcing RX; TX locked until reboot");
        const int result = ptt.abort(rig);
        ptt_retry_at = esp_timer_get_time() + 1000000;
        if (result != RIG_OK) {
            ESP_LOGE(tag, "UNKEY NOT CONFIRMED (%d); manually return radio to RX", result);
        }
    }
    if (client >= 0) {
        ESP_LOGI(tag, "CAT client disconnected");
    }
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
    hamlib_receive_stream().close();
#endif
    close_socket(client);
    client = -1;
    input_size = 0;
    reply.length = 0;
    reply.close = false;
    sent = 0;
}

void HamlibCatServer::stop(RIG *rig)
{
    close_client(rig);
    close_socket(listener);
    listener = -1;
}

void HamlibCatServer::poll(RIG *rig, bool network_up, uint32_t network_epoch)
{
    const int64_t now = esp_timer_get_time();
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
    if (ptt.active() && hamlib_transmit_stream().faulted()) {
        ESP_LOGE(tag, "TX audio fault: forcing RX; TX locked until reboot");
        close_client(rig);
        return;
    }
#endif
    if (now >= ptt_retry_at) {
        const bool was_tripped = ptt.tripped();
        const int result = ptt.poll(rig, now);
        if (result != RIG_OK) {
            ptt_retry_at = esp_timer_get_time() + 1000000;
            ESP_LOGE(tag, "UNKEY NOT CONFIRMED (%d); TX locked; manually return radio to RX", result);
        }
        if (!was_tripped && ptt.tripped()) {
            ESP_LOGE(tag, "PTT 180s deadline reached; forcing RX; TX locked until reboot");
            close_client(rig);
        }
    }
    if (ptt.tripped() && ptt.active()) {
        stop(rig);
        return;
    }
    if (epoch != network_epoch) {
        stop(rig);
        epoch = network_epoch;
        retry_at = 0;
    }
    if (!network_up || !rig) {
        stop(rig);
        return;
    }
    if (listener < 0) {
        if (now < retry_at) {
            return;
        }
        retry_at = now + 1000000;
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener < 0) {
            ESP_LOGE(tag, "CAT listen socket allocation failed: errno=%d", errno);
            return;
        }
        const int reuse = 1;
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons(4532);
        if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0 ||
            !nonblocking(listener) ||
            bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
            listen(listener, 1) != 0) {
            ESP_LOGE(tag, "Cannot listen on TCP 4532: errno=%d", errno);
            stop(rig);
            return;
        }
        ESP_LOGW(tag, "CAT listening on TCP 4532: one client, trusted LAN only; %s; %s",
                 ptt.enabled() ? "bench PTT with 180s limit" : "TX disabled",
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
                 "native RX/TX audio enabled");
#elif CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
                 "native receive audio enabled");
#else
                 "audio disabled");
#endif
    }
    sockaddr_in peer = {};
    socklen_t peer_size = sizeof(peer);
    const int incoming = accept(listener, reinterpret_cast<sockaddr *>(&peer), &peer_size);
    if (incoming >= 0) {
        if (client >= 0 || !nonblocking(incoming)) {
            ESP_LOGW(tag, "Rejecting additional or unconfigurable CAT client");
            close_socket(incoming);
        } else {
            client = incoming;
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
            hamlib_receive_stream().attach(peer.sin_addr.s_addr);
#endif
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
            hamlib_transmit_stream().attach(peer.sin_addr.s_addr);
#endif
            last_activity = now;
            ESP_LOGI(tag, "CAT client connected");
        }
    } else if (!would_block()) {
        ESP_LOGE(tag, "CAT accept failed: errno=%d", errno);
        stop(rig);
        return;
    }
    if (client < 0) {
        return;
    }
    const bool audio_active =
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
        hamlib_receive_stream().active()
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
        || hamlib_transmit_stream().active()
#endif
        ;
#else
        false;
#endif
    if ((!audio_active && !ptt.active() && now - last_activity > 60000000) ||
        ((reply.length || input_size) && now - pending_since > 5000000)) {
        ESP_LOGW(tag, "Closing idle, incomplete, or stalled CAT connection");
        close_client(rig);
        return;
    }
    if (reply.length) {
        const int count = send(client, reply.text + sent, reply.length - sent, 0);
        if (count < 0 && would_block()) {
            return;
        }
        if (count <= 0) {
            ESP_LOGW(tag, "CAT send failed: errno=%d", errno);
            close_client(rig);
            return;
        }
        sent += size_t(count);
        last_activity = now;
        if (sent == reply.length) {
            if (reply.close) {
                close_client(rig);
                return;
            }
            reply.length = 0;
            sent = 0;
            pending_since = now;
        }
        return;
    }
    if (input_size < sizeof(input)) {
        const int count = recv(client, input + input_size, sizeof(input) - input_size, 0);
        if (count == 0 || (count < 0 && !would_block())) {
            if (count < 0) {
                ESP_LOGW(tag, "CAT receive failed: errno=%d", errno);
            }
            close_client(rig);
            return;
        }
        if (count > 0) {
            if (input_size == 0) {
                pending_since = now;
            }
            input_size += size_t(count);
            last_activity = now;
        }
    }
    for (size_t i = 0; i < input_size; ++i) {
        const unsigned char byte = input[i];
        if (byte == 0 || byte > 126 || (byte < 32 && byte != '\n' && byte != '\r' && byte != '\t')) {
            ESP_LOGW(tag, "Rejecting invalid CAT input");
            hamlib_cat_command(rig, nullptr, reply, &ptt, now);
            close_client(rig);
            return;
        }
        if (byte == '\n') {
            input[i] = '\0';
            const bool frequency_command = frequency_write(input);
            if (frequency_command) {
                ESP_LOGI(tag, "CAT frequency write received: %s", input);
            }
            const bool was_tripped = ptt.tripped();
            const int result = hamlib_cat_command(rig, input, reply, &ptt, now
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX
                                                  , &hamlib_receive_stream()
#endif
                                                  );
            if (!was_tripped && ptt.tripped()) {
                ESP_LOGE(tag, "CAT PTT safety trip; TX locked until reboot; RX confirmed=%s",
                         ptt.active() ? "no" : "yes");
                reply.close = true;
            }
            if (result != RIG_OK) {
                const char *name = reply.command_name ? reply.command_name : "unknown";
                const char *reason = rigerror2(result);
                const int reason_length = static_cast<int>(strcspn(reason, "\r\n"));
                if (reply.drain_pending && result == -RIG_ETIMEOUT) {
                    ESP_LOGI(tag, "CAT command %s pending: %s (audio still draining; retry, %d)",
                             name, input, result);
                } else if (result == -RIG_EINVAL && rf_power_query(input)) {
                    ESP_LOGW(tag, "CAT command %s rejected/failed: %s (%d: %.*s); if K3 TX meter "
                             "is ALC/CMP, select RF power/SWR to report power; meter setting unchanged",
                             name, input, result, reason_length, reason);
                } else {
                    ESP_LOGW(tag, "CAT command %s rejected/failed: %s (%d: %.*s)",
                             name, input, result, reason_length, reason);
                }
            } else if (frequency_command) {
                ESP_LOGI(tag, "CAT frequency write completed: %s", input);
            }
            input_size -= i + 1;
            memmove(input, input + i + 1, input_size);
            pending_since = now;
            if (reply.close && !reply.length) {
                close_client(rig);
            }
            return;
        }
    }
    if (input_size == sizeof(input)) {
        ESP_LOGW(tag, "Rejecting oversized CAT command");
        close_client(rig);
    }
}
#endif
