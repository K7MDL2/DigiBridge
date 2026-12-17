#pragma once

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define F_GETFL 1
#define F_SETFL 2
#define O_NONBLOCK 0x800
#else
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include "hamlib_cat_protocol.h"

int test_socket(int, int, int);
int test_setsockopt(int, int, int, const void *, socklen_t);
int test_bind(int, const sockaddr *, socklen_t);
int test_listen(int, int);
int test_accept(int, sockaddr *, socklen_t *);
int test_send(int, const void *, size_t, int);
int test_recv(int, void *, size_t, int);
int test_close(int);
int test_fcntl(int, int, ...);
int64_t esp_timer_get_time();
void test_log(const char *, const char *, ...);

#define socket test_socket
#define setsockopt test_setsockopt
#define bind test_bind
#define listen test_listen
#define accept test_accept
#define send test_send
#define recv test_recv
#define close(...) test_close(__VA_ARGS__)
#define fcntl test_fcntl
#define htonl(value) (value)
#define htons(value) (value)
#define ESP_LOGE test_log
#define ESP_LOGW test_log
#define ESP_LOGI test_log

#if CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX
struct TestAudioStream final : HamlibCatStreams {
    bool opened = false;
    bool failed = false;
    bool playing = false;
    int drain_result = -RIG_ENIMPL;
    bool drain_pending = false;
    int poll_calls = 0;
    void attach(uint32_t) { opened = failed = playing = false; }
    void close() { opened = playing = false; }
    bool active() { return opened; }
    bool faulted() { return opened && failed; }
    void set_ptt_state(bool value, int64_t) override { playing = value; }
    int poll(int64_t) { ++poll_calls; return RIG_OK; }
    int command(const char *name, char *const *, int, bool, HamlibCatReply &reply, int64_t) override {
        if (!std::strcmp(name, "stream_drain")) {
            reply.drain_pending = drain_pending;
            return drain_result;
        }
        return -RIG_ENIMPL;
    }
};
TestAudioStream &hamlib_receive_stream();
TestAudioStream &hamlib_transmit_stream();
#endif
