#include "hamlib_cat_server_test_stubs.h"
#include "hamlib_cat_server.h"
#include "hamlib/rig_state.h"

namespace {
int64_t now_us = 0;
std::deque<int> incoming;
std::vector<int> closed;
std::string input;
std::string output;
std::string logs;
bool peer_closed = false;
bool blocked_output = false;
}

#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
TestAudioStream &hamlib_receive_stream() { static TestAudioStream stream; return stream; }
TestAudioStream &hamlib_transmit_stream() { static TestAudioStream stream; return stream; }
#endif

int test_socket(int, int, int) { return 100; }
int test_setsockopt(int, int, int, const void *, socklen_t) { return 0; }
int test_bind(int, const sockaddr *, socklen_t) { return 0; }
int test_listen(int, int) { return 0; }
int test_accept(int, sockaddr *, socklen_t *) {
    if (incoming.empty()) { errno = EAGAIN; return -1; }
    const int fd = incoming.front(); incoming.pop_front(); return fd;
}
int test_send(int, const void *data, size_t count, int) {
    if (blocked_output) { errno = EAGAIN; return -1; }
    output.append(static_cast<const char *>(data), count); return int(count);
}
int test_recv(int, void *data, size_t count, int) {
    if (peer_closed) { return 0; }
    if (input.empty()) { errno = EAGAIN; return -1; }
    count = std::min(count, input.size());
    memcpy(data, input.data(), count); input.erase(0, count); return int(count);
}
int test_close(int fd) { closed.push_back(fd); return 0; }
int test_fcntl(int, int, ...) { return 0; }
int64_t esp_timer_get_time() { return now_us; }
void test_log(const char *, const char *format, ...) {
    char text[512];
    va_list args; va_start(args, format);
    vsnprintf(text, sizeof(text), format, args); va_end(args);
    logs += text; logs += '\n';
}

int main()
{
    static rig_caps caps = {};
    static rig_state state = {};
    RIG rig = {};
    rig.caps = &caps;
    rig.state_addr = &state;
    const auto keyed = [&]() {
        ptt_t value = RIG_PTT_OFF;
        assert(rig_get_ptt(&rig, RIG_VFO_CURR, &value) == RIG_OK);
        return value != RIG_PTT_OFF;
    };
    const auto start = [&](HamlibCatServer &server) {
        now_us = 0; incoming.clear(); closed.clear(); logs.clear();
        input = "T 1\n"; output.clear(); peer_closed = false; blocked_output = false;
        assert(server.prepare(&rig));
        incoming.push_back(101);
        server.poll(&rig, true, 1);
        assert(keyed());
        server.poll(&rig, true, 1);
    };
    {
        HamlibCatServer server;
        start(server);
        peer_closed = true;
        server.poll(&rig, true, 1);
        assert(!keyed());
        peer_closed = false; input = "T 1\n"; incoming.push_back(102);
        server.poll(&rig, true, 1);
        server.poll(&rig, true, 1);
        assert(!keyed() && output.find("RPRT -11\n") != std::string::npos);
        server.stop(&rig);
    }
    for (bool network_up : {false, true}) {
        HamlibCatServer server;
        start(server);
        server.poll(&rig, network_up, 2);
        assert(!keyed());
        server.stop(&rig);
    }
    {
        HamlibCatServer server;
        start(server);
        now_us = 179999999;
        server.poll(&rig, true, 1);
        assert(keyed());
        now_us = 180000000;
        server.poll(&rig, true, 1);
        assert(!keyed());
        assert(logs.find("180s deadline") != std::string::npos);
        assert(std::find(closed.begin(), closed.end(), 101) != closed.end());
        server.stop(&rig);
    }
    {
        HamlibCatServer server;
        start(server);
        incoming.push_back(102);
        server.poll(&rig, true, 1);
        assert(keyed());
        assert(std::find(closed.begin(), closed.end(), 102) != closed.end());
        input = "\x01\n";
        server.poll(&rig, true, 1);
        assert(!keyed());
        server.stop(&rig);
    }
    {
        HamlibCatServer server;
        start(server);
        input = "t\n";
        server.poll(&rig, true, 1);
        blocked_output = true;
        now_us = 5000001;
        server.poll(&rig, true, 1);
        assert(!keyed());
        server.stop(&rig);
    }
    {
        HamlibCatServer server;
        start(server);
        server.stop(&rig);
        assert(!keyed());
    }
#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
    {
        auto &rx = hamlib_receive_stream();
        const int polls = rx.poll_calls;
        HamlibCatServer server;
        start(server);
        input = "t\n";
        server.poll(&rig, true, 1);
        server.poll(&rig, true, 1);
        assert(rx.poll_calls == polls);
        assert(rx.poll(now_us) == RIG_OK);
        assert(rx.poll_calls == polls + 1);
        server.stop(&rig);
    }
    std::puts("CAT owner leaves RX transport servicing to the independent worker");
    {
        HamlibCatServer server;
        start(server);
        auto &audio = hamlib_transmit_stream();
        audio.opened = true;
        audio.failed = true;
        server.poll(&rig, true, 1);
        assert(!keyed() && !audio.playing && !audio.opened);
        assert(logs.find("TX audio fault: forcing RX") != std::string::npos);
        incoming.push_back(102);
        input = "T 3\n";
        server.poll(&rig, true, 1);
        server.poll(&rig, true, 1);
        assert(!keyed() && output.find("RPRT -11\n") != std::string::npos);
        server.stop(&rig);
    }
    std::puts("CAT owner TX-audio fault: playback invalidation, checked RX, session teardown and reboot-only TX lockout passed");
#endif
    std::puts("CAT server PTT: EOF, network/epoch loss, exact deadline, invalid input, stalled output and stop passed");
}
