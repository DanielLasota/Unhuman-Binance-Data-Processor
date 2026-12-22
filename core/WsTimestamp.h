#pragma once

#ifdef BUILDING_LIBCURL
#include "curl_setup.h"
#include <errno.h>
#include <string.h>
#else
#include <curl/curl.h>
#endif
#include <stdint.h>
#include <sys/socket.h>
#include <time.h>
#include <linux/errqueue.h>
#include <linux/net_tstamp.h>
#ifndef SO_TIMESTAMPING_NEW
#include <asm/socket.h>
#endif


struct WsTimestamp {
        uint64_t ns;
        int loopback;
        int setupError;
        int missing;
};

static inline uint64_t wsTimestampNs(const struct scm_timestamping64 *timestamps, int loopback) {
    const struct __kernel_timespec ts = timestamps->ts[loopback ? 0 : 2];
    if (ts.tv_sec <= 0 || ts.tv_sec > INT64_MAX / 1000000000 || (uint64_t)ts.tv_nsec >= 1000000000ULL)
        return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

#ifdef __cplusplus
extern "C" {
#endif
int enableWsTimestamp(void *context, curl_socket_t socket, curlsocktype purpose);
#ifdef __cplusplus
}
#endif

#ifdef BUILDING_LIBCURL
int enableWsTimestamp(void *context, curl_socket_t socket, curlsocktype purpose) {
    struct WsTimestamp *timestamp = context;
    const int flags = timestamp->loopback ? SOF_TIMESTAMPING_RX_SOFTWARE | SOF_TIMESTAMPING_SOFTWARE
                                          : SOF_TIMESTAMPING_RX_HARDWARE | SOF_TIMESTAMPING_RAW_HARDWARE;
    (void)purpose;
    if (setsockopt(socket, SOL_SOCKET, SO_TIMESTAMPING_NEW, &flags, sizeof(flags)) != 0) {
        timestamp->setupError = errno;
        return CURL_SOCKOPT_ERROR;
    }
    return CURL_SOCKOPT_OK;
}

static ssize_t receiveTimestamped(int socket, void *buffer, size_t size, struct WsTimestamp *timestamp) {
    union {
            struct cmsghdr alignment;
            unsigned char bytes[CMSG_SPACE(sizeof(struct scm_timestamping64))];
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
    header = CMSG_FIRSTHDR(&message);
    if (!(message.msg_flags & MSG_CTRUNC) && header && header->cmsg_level == SOL_SOCKET &&
        header->cmsg_type == SO_TIMESTAMPING_NEW && header->cmsg_len == CMSG_LEN(sizeof(struct scm_timestamping64))) {
        struct scm_timestamping64 timestamps;
        memcpy(&timestamps, CMSG_DATA(header), sizeof(timestamps));
        timestamp->ns = wsTimestampNs(&timestamps, timestamp->loopback);
        if (timestamp->ns)
            return count;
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
