#pragma once

#include "core/Network.hpp"
#include <cerrno>
#include <cstdint>
#include <format>
#include <linux/sockios.h>
#include <linux/tcp.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>


namespace TcpDiagnostics {
inline int activeSocket(CURL *handle) {
    curl_socket_t fd = CURL_SOCKET_BAD;
    if (curl_easy_getinfo(handle, CURLINFO_ACTIVESOCKET, &fd) != CURLE_OK)
        return CURL_SOCKET_BAD;
    return fd;
}

inline std::string identity(CURL *handle) {
    const auto fd = activeSocket(handle);
    std::uint64_t cookie = 0;
    socklen_t size = sizeof(cookie);
    const bool known = fd >= 0 && getsockopt(fd, SOL_SOCKET, SO_COOKIE, &cookie, &size) == 0;
    return std::format(
        " pid={} tid={} fd={} socketCookie={}",
        getpid(),
        gettid(),
        fd,
        known ? std::to_string(cookie) : "unknown"
    );
}

inline std::string snapshot(CURL *handle) {
    const auto fd = activeSocket(handle);
    if (fd < 0)
        return " tcpInfo=unavailable";
    tcp_info info{};
    socklen_t size = sizeof(info);
    if (getsockopt(fd, IPPROTO_TCP, TCP_INFO, &info, &size) != 0)
        return std::format(" tcpInfoError={}", errno);
    std::string result;
    const auto base = reinterpret_cast<std::uintptr_t>(&info);
    auto field = [&](const char *name, const auto &value) {
        if (reinterpret_cast<std::uintptr_t>(&value) - base + sizeof(value) <= size)
            result += std::format(" {}={}", name, value);
    };
    field("tcpState", info.tcpi_state);
    field("rttUs", info.tcpi_rtt);
    field("rttVarUs", info.tcpi_rttvar);
    field("minRttUs", info.tcpi_min_rtt);
    field("rtoUs", info.tcpi_rto);
    field("totalRetrans", info.tcpi_total_retrans);
    field("lost", info.tcpi_lost);
    field("unacked", info.tcpi_unacked);
    field("sndCwnd", info.tcpi_snd_cwnd);
    field("rcvSpace", info.tcpi_rcv_space);
    field("bytesReceived", info.tcpi_bytes_received);
    field("bytesSent", info.tcpi_bytes_sent);
    field("bytesRetrans", info.tcpi_bytes_retrans);
    field("segsIn", info.tcpi_segs_in);
    field("segsOut", info.tcpi_segs_out);
    field("rcvOooPack", info.tcpi_rcv_ooopack);
    field("lastDataRecvMs", info.tcpi_last_data_recv);
    field("lastAckRecvMs", info.tcpi_last_ack_recv);
    auto option = [&](const char *name, int key) {
        int value = 0;
        socklen_t length = sizeof(value);
        if (getsockopt(fd, SOL_SOCKET, key, &value, &length) == 0)
            result += std::format(" {}={}", name, value);
    };
    option("rcvBuf", SO_RCVBUF);
    option("sndBuf", SO_SNDBUF);
    option("incomingCpu", SO_INCOMING_CPU);
    option("napiId", SO_INCOMING_NAPI_ID);
    int bytes = 0;
    if (ioctl(fd, SIOCINQ, &bytes) == 0)
        result += std::format(" inQueue={}", bytes);
    if (ioctl(fd, SIOCOUTQ, &bytes) == 0)
        result += std::format(" outQueue={}", bytes);
    return result;
}
}
