#pragma once

#include "hamlib_cat_protocol.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#endif
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

extern "C" {
#include "stream_proto.h"
}

namespace hamlib_audio {
inline void warning(const char *message)
{
#ifdef ESP_PLATFORM
    ESP_LOGW("hamlib_audio", "%s", message);
#else
    std::fprintf(stderr, "hamlib_audio: %s\n", message);
#endif
}

inline bool would_block()
{
#ifdef _WIN32
    const int error = WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

inline bool nonblocking(intptr_t fd)
{
#ifdef _WIN32
    unsigned long mode = 1;
    return ioctlsocket(fd, FIONBIO, &mode) == 0;
#else
    const int flags = fcntl(fd, F_GETFL, 0);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

inline bool number(const char *text, long &value)
{
    char *end = nullptr;
    errno = 0;
    value = std::strtol(text, &end, 10);
    return *text && !*end && !errno;
}

inline int append(HamlibCatReply &reply, const char *text)
{
    const size_t size = std::strlen(text);
    if (size >= sizeof(reply.text) - reply.length) {
        return -RIG_EINTERNAL;
    }
    std::memcpy(reply.text + reply.length, text, size + 1);
    reply.length += size;
    return RIG_OK;
}

inline void close_socket(intptr_t fd)
{
    if (fd >= 0 && socket_close(fd) != 0) {
        warning("UDP socket close failed");
    }
}
}
