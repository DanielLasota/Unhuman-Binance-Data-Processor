#pragma once

#ifdef BUILDING_LIBCURL
#include "curl_setup.h"
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#else
#include <curl/curl.h>
#endif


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
    (void)context;
    (void)purpose;
    if (setsockopt(socket, SOL_SOCKET, SO_TIMESTAMP, &enabled, sizeof(enabled)) != 0)
        return CURL_SOCKOPT_ERROR;
    return CURL_SOCKOPT_OK;
}

static ssize_t receiveTimestamped(int socket, void *buffer, size_t size, uint64_t *timestampNs) {
    union {
            struct cmsghdr alignment;
            unsigned char bytes[CMSG_SPACE(sizeof(struct timeval))];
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
    *timestampNs = 0;
    if (message.msg_flags & MSG_CTRUNC)
        return count;
    for (header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_TIMESTAMP &&
            header->cmsg_len == CMSG_LEN(sizeof(struct timeval))) {
            struct timeval timestamp;
            memcpy(&timestamp, CMSG_DATA(header), sizeof(timestamp));
            *timestampNs = (uint64_t)timestamp.tv_sec * 1000000000ULL + (uint64_t)timestamp.tv_usec * 1000ULL;
            break;
        }
    }
    return count;
}

#undef sread
#define sread(socket, buffer, size)                                                                                    \
    (data->set.fsockopt == enableWsTimestamp && data->set.sockopt_client                                               \
         ? receiveTimestamped(socket, buffer, size, data->set.sockopt_client)                                          \
         : recv(socket, buffer, size, 0))
#endif
