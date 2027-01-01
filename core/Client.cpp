#include "core/Client.hpp"
#include "core/Tcp.hpp"
#include "core/URLFactory.hpp"
#include "core/Ws.hpp"
#include "utils/TimeUtils.hpp"
#include <arpa/inet.h>
#include <netdb.h>
#include <sched.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <linux/capability.h>
#include <sys/wait.h>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <format>
#include <iostream>
#include <thread>


namespace {
using namespace std::chrono_literals;

bool resolve(const std::string &url, const std::string &ip, std::uint32_t &peer) {
    if (!ip.empty())
        return inet_pton(AF_INET, ip.c_str(), &peer) == 1;
    const auto host = url.substr(6, url.find_first_of(":/", 6) - 6);
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *addresses{};
    if (getaddrinfo(host.c_str(), nullptr, &hints, &addresses))
        return false;
    peer = reinterpret_cast<sockaddr_in *>(addresses->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(addresses);
    return true;
}

int number(std::string_view text) {
    int value{};
    const auto end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, value);
    return error == std::errc{} && ptr == end ? value : -1;
}

bool shutdownNotice(std::string_view payload, PacketLink &link) {
    if (payload.size() < 26 || (payload[11] != '!' && payload.starts_with("{\"stream\":\"")))
        return false;
    if (!payload.contains("!serverShutdown"))
        return false;
    for (const auto token : {"{", "\"stream\"", ":", "\"!serverShutdown\""}) {
        const auto first = payload.find_first_not_of(" \r\n\t");
        if (first == payload.npos || !payload.substr(first).starts_with(token))
            return false;
        payload.remove_prefix(first + std::strlen(token));
    }
    link.shutdownNotice.store(true, std::memory_order_release);
    return true;
}
}

Client::Client(const AssetParams &ap, const bool cid, SRB &srb, const sCfg &cfg):
    cid(cid),
    srb(srb),
    cfg(cfg),
    url(URLFactory::getStreamUrl(ap)),
    lane(apSrbIdx(ap.market, ap.streamType)),
    slot(4 * (ap.market == Market::UsdMFutures) + 2 * (ap.streamType == StreamType::DifferenceDepthStream) + cid) {
}

Client::~Client() {
    close();
}

void Client::run(Dpdk &device) {
    if (channel.descriptor() < 0 || srb.descriptor() < 0) {
        result = ClientStatus::Process;
        return;
    }
    if (pid > 0 || network || cfg.cliCpus[lane] < 0 || cfg.cliCpus[lane] >= CPU_SETSIZE) {
        result = ClientStatus::Configuration;
        return;
    }
    auto &link = channel.get();
    if (!resolve(url, cfg.cliIps[lane], link.peer)) {
        result = ClientStatus::Disconnected;
        return;
    }
    link.immediateAck = cfg.immediateAck;
    link.cpu = cfg.cliCpus[lane];
    device.configure(link, slot);
    device.attach(slot, &link);
    network = &device;
    spawn();
}

void Client::spawn() {
    auto cpu = std::to_string(cfg.cliCpus[lane]);
    auto timeout = std::to_string(cfg.connTimeOutS);
    auto parent = std::to_string(getpid());
    char name[] = "UnhumanClient";
    char *args[] =
        {name, url.data(), const_cast<char *>(cfg.caFile.c_str()), cpu.data(), timeout.data(), parent.data(), nullptr};
    const auto *path = getenv("LD_LIBRARY_PATH");
    auto libraries = std::string("LD_LIBRARY_PATH=") + (path ? path : "");
    char *environment[] = {libraries.data(), nullptr};

    result = ClientStatus::Process;
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions))
        return;
    for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd) {
        struct stat info{};
        if ((fstat(fd, &info) || S_ISSOCK(info.st_mode)) &&
            posix_spawn_file_actions_addopen(&actions, fd, "/dev/null", O_RDWR, 0)) {
            posix_spawn_file_actions_destroy(&actions);
            return;
        }
    }
    const int ring = fcntl(srb.descriptor(), F_DUPFD_CLOEXEC, 5);
    const int packets = fcntl(channel.descriptor(), F_DUPFD_CLOEXEC, 5);
    pid_t child{};
    if (ring >= 0 && packets >= 0 && !posix_spawn_file_actions_adddup2(&actions, ring, 3) &&
        !posix_spawn_file_actions_adddup2(&actions, packets, 4) &&
        !posix_spawn_file_actions_addclosefrom_np(&actions, 5) &&
        !posix_spawn(&child, "/proc/self/exe", &actions, nullptr, args, environment)) {
        pid = child;
        result = ClientStatus::Ok;
    }
    if (ring >= 0)
        ::close(ring);
    if (packets >= 0)
        ::close(packets);
    posix_spawn_file_actions_destroy(&actions);
}

void Client::collect(int flags) {
    int code{};
    pid_t done;
    do {
        done = waitpid(pid, &code, flags);
    } while (done < 0 && errno == EINTR);
    if (!done)
        return;
    pid = -1;
    result = done > 0 && WIFEXITED(code) && WEXITSTATUS(code) <= static_cast<int>(ClientStatus::Device)
        ? static_cast<ClientStatus>(WEXITSTATUS(code))
        : ClientStatus::Process;
    if (result == ClientStatus::Ok && !channel.get().stop.load(std::memory_order_acquire))
        result = ClientStatus::Process;
    channel.get().open.store(false, std::memory_order_release);
}

ClientStatus Client::status() {
    if (channel.descriptor() < 0)
        return ClientStatus::Process;
    if (pid > 0)
        collect(WNOHANG);
    const auto &link = channel.get();
    if (!announced && isOpen()) {
        announced = true;
        std::array<char, INET_ADDRSTRLEN> ip{};
        inet_ntop(AF_INET, &link.peer, ip.data(), ip.size());
        std::cout << std::format(
                         "{} Starting | Client {} cid={} pid={} {} -> {}:443 {} {} scale={} SACK={}\n",
                         getUtcIsoTs(),
                         slot / 2,
                         cid,
                         pid,
                         link.port,
                         ip.data(),
                         link.protocol.data(),
                         link.cipher.data(),
                         link.receiveScale,
                         link.sack
                     )
                  << std::flush;
    }
    if (!receiving && announced && pid > 0 && link.received.load(std::memory_order_acquire)) {
        receiving = true;
        std::cout << std::format("{} Receiving | Client {} cid={} pid={}\n", getUtcIsoTs(), slot / 2, cid, pid)
                  << std::flush;
    }
    if (!overrunReported && link.rxMissed.load(std::memory_order_relaxed)) {
        overrunReported = true;
        std::cout << std::format("{} RX packet loss before TCP | Client {} cid={}\n", getUtcIsoTs(), slot / 2, cid)
                  << std::flush;
    }
    const auto error = link.error.load(std::memory_order_acquire);
    return error == ClientStatus::Ok ? result : error;
}

ClientStatus Client::close() {
    if (channel.descriptor() < 0)
        return ClientStatus::Process;
    auto &link = channel.get();
    if (pid > 0) {
        link.stop.store(true, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + 2500ms;
        while (pid > 0 && std::chrono::steady_clock::now() < deadline) {
            collect(WNOHANG);
            if (pid > 0)
                std::this_thread::sleep_for(1ms);
        }
        if (pid > 0) {
            kill(pid, SIGKILL);
            collect(0);
        }
    }
    if (network) {
        const auto deadline = std::chrono::steady_clock::now() + 120ms;
        while (!link.tx.empty() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        if (!link.tx.empty() && result == ClientStatus::Ok)
            result = ClientStatus::Device;
        network->attach(slot, nullptr);
        network = nullptr;
        const auto &rx = link.rxQueues;
        std::cout
            << std::format(
                   "{} Closed | Client {} cid={} port={} status={} RX=[{},{},{},{}] TX={} busy={} unsent={} messages={} "
                   "SRBmax={} heldMax={} minCredit={} zero={} timerMaxNs={} ACK={} minRwnd={} pbufMax={} retransmit={} "
                   "tcpDrops={} pongs={} timerChecks={} peerClose={} tlsShutdown={} tlsError=0x{:x} rxMissed={} "
                   "tcpBufferedMax={}\n",
                   getUtcIsoTs(),
                   slot / 2,
                   cid,
                   link.port,
                   static_cast<int>(status()),
                   rx[0],
                   rx[1],
                   rx[2],
                   rx[3],
                   link.txPackets,
                   link.txBusy,
                   link.txUnsent,
                   link.messages,
                   link.highWater,
                   link.heldMax,
                   link.minWindow,
                   link.zeroWindow,
                   link.maxTimerGapNs,
                   link.acks,
                   link.acks ? link.minAdvertised << link.receiveScale : 0,
                   link.peakPbufs,
                   link.retransmissions,
                   link.tcpDrops,
                   link.pongs,
                   link.timerChecks,
                   link.peerClose,
                   link.tlsShutdown,
                   link.tlsError,
                   link.rxMissed.load(std::memory_order_relaxed),
                   link.peakBuffered
               )
            << std::flush;
    }
    return status();
}

int Client::worker(char **argv) {
    __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3, 0};
    __user_cap_data_struct caps[2]{};
    if (syscall(SYS_capset, &header, caps) || prctl(PR_SET_NAME, "UnhumanClient"))
        return static_cast<int>(ClientStatus::Configuration);
    const auto cpu = number(argv[3]);
    const auto timeout = number(argv[4]);
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != number(argv[5]) || cpu < 0 || cpu >= CPU_SETSIZE ||
        timeout <= 0 || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
        return static_cast<int>(ClientStatus::Configuration);
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(cpu, &mask);
    if (sched_setaffinity(0, sizeof(mask), &mask))
        return static_cast<int>(ClientStatus::Configuration);

    SRB ring(3);
    SharedMemory<PacketLink> channel(4);
    if (ring.descriptor() < 0 || channel.descriptor() < 0)
        return static_cast<int>(ClientStatus::Process);
    auto &link = channel.get();
    Tcp tcp(link);
    Ws ws(tcp, argv[1], argv[2], timeout);
    ws.onOpen = [&] {
        std::snprintf(link.protocol.data(), link.protocol.size(), "%s", SSL_get_version(ws.tls.get()));
        std::snprintf(link.cipher.data(), link.cipher.size(), "%s", SSL_get_cipher_name(ws.tls.get()));
        link.open.store(true, std::memory_order_release);
    };
    const Ws::MessageHandler publish = [&](std::string_view payload, std::uint64_t ns) {
        if (shutdownNotice(payload, link)) [[unlikely]]
            return true;
        if (!ring.putNowait(payload, ns))
            return false;
        if (!link.messages++) [[unlikely]]
            link.received.store(true, std::memory_order_release);
        return true;
    };
    std::string held;
    held.reserve(2 * SRB::capacity);
    std::size_t begin{};
    const auto freeHeld = [&] {
        return SRB::capacity - (held.size() - begin);
    };
    const Ws::MessageHandler stage = [&](std::string_view payload, std::uint64_t ns) {
        if (shutdownNotice(payload, link))
            return true;
        const auto total = payload.size() + SRB::metaSize;
        if (total > freeHeld())
            return false;
        if (held.size() + total > 2 * SRB::capacity) {
            held.erase(0, begin);
            begin = 0;
        }
        const auto size = static_cast<std::uint32_t>(payload.size());
        held.append(reinterpret_cast<const char *>(&ns), sizeof(ns));
        held.append(reinterpret_cast<const char *>(&size), sizeof(size));
        held.append(payload);
        link.heldMax = std::max(link.heldMax, held.size() - begin);
        return true;
    };
    using Clock = std::chrono::steady_clock;
    Clock::time_point stalled{}, closing{};
    ClientStatus status{};
    unsigned idle{};
    std::uint64_t served{};
    for (;;) {
        const bool stopping = link.stop.load(std::memory_order_acquire);
        const auto error = link.error.load(std::memory_order_acquire);
        if (error != ClientStatus::Ok) [[unlikely]] {
            if (held.empty() && link.rx.empty() && !tcp.readable() && !ws.deferred &&
                (!ws.tls || !SSL_pending(ws.tls.get()))) {
                status = error;
                break;
            }
        }
        if (stopping || ws.isClosed()) [[unlikely]] {
            if (stopping && error == ClientStatus::Ok)
                ws.close();
            if (held.empty() && ws.isClosed())
                break;
            if (closing == Clock::time_point{})
                closing = Clock::now() + (ws.isClosed() ? 100ms : 2200ms);
            if (Clock::now() >= closing) {
                status = ws.pendingBytes() || !held.empty() ? ClientStatus::RingFull : ClientStatus::Timeout;
                break;
            }
        }
        auto used = ring.usedByProducer();
        link.highWater = std::max(link.highWater, used);
        constexpr auto high = SRB::capacity * 7 / 8;
        if (!held.empty() && used < high) [[unlikely]] {
            const auto start = begin;
            for (int i = 0; i < 128 && begin < held.size() && begin - start < 65536; ++i) {
                const auto *record = held.data() + begin;
                std::uint64_t stamp;
                std::uint32_t size;
                std::memcpy(&stamp, record, sizeof(stamp));
                std::memcpy(&size, record + sizeof(stamp), sizeof(size));
                if (!publish({record + SRB::metaSize, size}, stamp))
                    break;
                begin += size + SRB::metaSize;
            }
            if (begin != start) {
                stalled = {};
                used = ring.usedByProducer();
                link.highWater = std::max(link.highWater, used);
            }
            if (begin == held.size()) {
                held.clear();
                begin = 0;
            }
        }
        const bool pressure = !held.empty() || used >= high || ws.pendingBytes() > SRB::capacity - used;
        if (pressure) [[unlikely]] {
            if (stalled == Clock::time_point{})
                stalled = Clock::now();
            else if (Clock::now() - stalled >= 5s) {
                status = ClientStatus::RingFull;
                break;
            }
        } else {
            stalled = {};
        }
        if (ws.isClosed()) {
            tcp.poll();
            continue;
        }
        if (ws.poll(pressure ? stage : publish, pressure && ws.pendingBytes() > freeHeld()))
            idle = 0;
        else if ((++idle & 7) == 0 && link.sharedCpu.load(std::memory_order_relaxed)) {
            const auto peer = link.peerRx.load(std::memory_order_relaxed);
            if ((peer != served || idle >= 2048) && link.rx.empty()) {
                served = peer;
                idle = 0;
                sched_yield();
            }
        }
    }
    link.open.store(false, std::memory_order_release);
    link.pongs = ws.pongs;
    link.peerClose = ws.peerClose;
    link.tlsShutdown = ws.tls ? SSL_get_shutdown(ws.tls.get()) : 0;
    link.tlsError = ws.tlsError;
    tcp.finish();
    if (status != ClientStatus::Ok)
        return static_cast<int>(status);
    if (tcp.status() != ClientStatus::Ok && tcp.status() != ClientStatus::Disconnected)
        return static_cast<int>(tcp.status());
    return static_cast<int>(ws.pendingBytes() || !held.empty() ? ClientStatus::RingFull : ws.status());
}
