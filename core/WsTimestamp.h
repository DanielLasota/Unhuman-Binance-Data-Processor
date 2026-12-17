#pragma once

#ifdef BUILDING_LIBCURL
#include "curl_setup.h"
#include <errno.h>
#include <linux/time_types.h>
#include <string.h>
#include <time.h>
#else
#include <curl/curl.h>
#endif
#include <stdint.h>
#include <sys/socket.h>
#ifndef SO_TIMESTAMPNS_NEW
#include <asm/socket.h>
#endif


struct WsTimestamp {
        uint64_t ns;
        uint64_t returnedNs;
        int recording;
        int setupError;
        int missing;
};

#ifdef __cplusplus
extern "C" {
#endif
int enableWsTimestamp(void *context, curl_socket_t socket, curlsocktype purpose);
#ifdef __cplusplus
}
#endif

#ifdef BUILDING_LIBCURL
int enableWsTimestamp(void *context, curl_socket_t socket, curlsocktype purpose) {
    const int enabled = 1;
    (void)purpose;
    if (setsockopt(socket, SOL_SOCKET, SO_TIMESTAMPNS_NEW, &enabled, sizeof(enabled)) != 0) {
        ((struct WsTimestamp *)context)->setupError = errno;
        return CURL_SOCKOPT_ERROR;
    }
    return CURL_SOCKOPT_OK;
}

static ssize_t receiveTimestamped(int socket, void *buffer, size_t size, struct WsTimestamp *timestamp) {
    union {
            struct cmsghdr alignment;
            unsigned char bytes[CMSG_SPACE(sizeof(struct __kernel_timespec))];
    } control;
    struct iovec payload = {buffer, size};
    struct msghdr message = {0};
    struct cmsghdr *header;
    ssize_t count;
    message.msg_iov = &payload;
    message.msg_iovlen = 1;
    message.msg_control = control.bytes;
    message.msg_controllen = sizeof(control.bytes);
    count = recvmsg(socket, &message, 0);
    if (count <= 0)
        return count;
    if (timestamp->recording) {
        struct timespec now;
        timestamp->returnedNs =
            clock_gettime(CLOCK_REALTIME, &now) == 0 ? (uint64_t)now.tv_sec * 1000000000ULL + (uint64_t)now.tv_nsec : 0;
    }
    header = CMSG_FIRSTHDR(&message);
    if (!(message.msg_flags & MSG_CTRUNC) && header && header->cmsg_level == SOL_SOCKET &&
        header->cmsg_type == SO_TIMESTAMPNS_NEW && header->cmsg_len == CMSG_LEN(sizeof(struct __kernel_timespec))) {
        struct __kernel_timespec ts;
        memcpy(&ts, CMSG_DATA(header), sizeof(ts));
        if (ts.tv_sec >= 0 && (uint64_t)ts.tv_nsec < 1000000000ULL) {
            timestamp->ns = (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
            return count;
        }
    }
    timestamp->missing = 1;
    return count;
}

#undef sread
#define sread(socket, buffer, size)                                                                                    \
    (data->set.fsockopt == enableWsTimestamp && data->set.sockopt_client                                               \
         ? receiveTimestamped(socket, buffer, size, data->set.sockopt_client)                                          \
         : recv(socket, buffer, size, 0))
#endif
