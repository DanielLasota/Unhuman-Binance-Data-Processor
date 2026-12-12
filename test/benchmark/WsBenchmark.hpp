#pragma once

#include "BenchmarkCpus.hpp"
#include "CompilerInfo.hpp"
#include "core/Network.hpp"
#include "utils/Runtime.hpp"
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <set>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <cerrno>
#include <linux/perf_event.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <sys/socket.h>
#endif


namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t batchMessages = 10'000;
constexpr int batches = 100;
constexpr int rounds = 15;
constexpr auto messages = batchMessages * batches;

[[noreturn]] void fail(const char *message) {
    std::cerr << "Benchmark failed: " << message << '\n';
    ERR_print_errors_fp(stderr);
    std::exit(EXIT_FAILURE);
}

struct Batch {
        std::string frames;
        std::size_t payloadBytes = 0;
};

void appendFrame(std::string &frames, std::string_view payload) {
    const std::uint64_t size = payload.size();
    frames += static_cast<char>(0x81);
    if (size < 126)
        frames += static_cast<char>(size);
    else {
        const int lengthBytes = size <= 65535 ? 2 : 8;
        frames += static_cast<char>(lengthBytes == 2 ? 126 : 127);
        for (int i = lengthBytes - 1; i >= 0; --i)
            frames += static_cast<char>((size >> (8 * i)) & 255);
    }
    frames += payload;
}

Batch loadBatch(const char *file, auto onPayload) {
    std::ifstream input(std::filesystem::path(benchmarkDir) / file);
    Batch batch;
    std::string payload;
    for (std::size_t i = 0; i < batchMessages; ++i) {
        std::uint64_t ts;
        if (!(input >> ts) || input.get() != '\t' || !std::getline(input, payload) || payload.empty())
            fail("Invalid or missing benchmark record");
        onPayload(payload, batch.frames.size());
        appendFrame(batch.frames, payload);
        batch.payloadBytes += payload.size();
    }
    if (input.peek() != std::char_traits<char>::eof())
        fail("Unexpected extra benchmark record");
    return batch;
}

inline Batch loadBatch(const char *file) {
    return loadBatch(file, [](const auto &, std::size_t) {
    });
}

void writeTls(SSL *tls, std::string_view bytes) {
    std::size_t written;
    if (SSL_write_ex(tls, bytes.data(), bytes.size(), &written) != 1 || written != bytes.size())
        fail("TLS batch write failed");
}

void sendRecords(BIO *socket, std::string_view remaining) {
    while (!remaining.empty()) {
        std::size_t written = 0;
        const auto chunk = std::min<std::size_t>(remaining.size(), 64 * 1024);
        if (BIO_write_ex(socket, remaining.data(), chunk, &written) != 1 || !written)
            fail("TCP batch write failed");
        remaining.remove_prefix(written);
    }
}

void upgrade(SSL *tls) {
    std::string request;
    std::array<char, 2048> buffer;
    while (!request.ends_with("\r\n\r\n")) {
        const int n = SSL_read(tls, buffer.data(), static_cast<int>(buffer.size()));
        if (n <= 0 || request.size() + n > 16384)
            fail("Invalid upgrade request");
        request.append(buffer.data(), n);
    }
    constexpr std::string_view header = "\r\nSec-WebSocket-Key: ";
    const auto pos = request.find(header);
    if (pos == std::string::npos)
        fail("Missing WebSocket key");
    const auto key = pos + header.size();
    writeTls(
        tls,
        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
            websocketAccept(std::string_view(request).substr(key, request.find("\r\n", key) - key)) + "\r\n\r\n"
    );
}

void drain(std::size_t &count, std::size_t expected, auto poll) {
    const auto deadline = Clock::now() + std::chrono::seconds(60);
    unsigned idle = 0;
    while (count < expected) {
        if (!poll() && ++idle % 65536 == 0 && Clock::now() >= deadline)
            fail("Receive stalled before the expected count");
    }
    if (count != expected)
        fail("Unexpected receive count");
}

enum class Receiver {
    WebSocket,
    Tls,
    Tcp
};

struct Run {
        double senderSeconds;
        double receiverSeconds;
        double prepareSeconds;
        std::uint64_t ciphertextBytes;
        std::string protocol;
        std::array<double, batches> writeUs;
        std::uint64_t senderCycles;
        std::uint64_t clientCycles;
};

struct ThreadCycles {
#ifndef _WIN32
        perf_event_attr event{};
        int fd;
        ThreadCycles() {
            event.size = sizeof(event);
            event.type = PERF_TYPE_HARDWARE;
            event.config = PERF_COUNT_HW_CPU_CYCLES;
            event.exclude_kernel = 1;
            event.exclude_hv = 1;
            fd = static_cast<int>(syscall(SYS_perf_event_open, &event, 0, -1, -1, PERF_FLAG_FD_CLOEXEC));
        }
        ~ThreadCycles() {
            if (fd >= 0)
                close(fd);
        }
#endif
        std::uint64_t readCycles() const {
            std::uint64_t value;
#ifdef _WIN32
            return QueryThreadCycleTime(GetCurrentThread(), &value) ? value : 0;
#else
            return fd >= 0 && read(fd, &value, sizeof(value)) == sizeof(value) ? value : 0;
#endif
        }
};

int setSocketBuffer(curl_socket_t socket, int option) {
    const int bytes = option == SO_SNDBUF ? 256 * 1024 : 2 * 1024 * 1024;
    return setsockopt(socket, SOL_SOCKET, option, reinterpret_cast<const char *>(&bytes), sizeof(bytes));
}

inline auto connectTls(const std::string &address) {
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl)
        fail("Cannot initialize TLS drain");
    configureHttp(curl.get(), "https://" + address, wsCert, 15);
    if (curl_easy_setopt(curl.get(), CURLOPT_CONNECT_ONLY, 1L) != CURLE_OK)
        fail("Cannot configure TLS control connection");
#ifdef _WIN32
    const auto configureSocket = +[](void *, curl_socket_t socket, curlsocktype) {
        return setSocketBuffer(socket, SO_RCVBUF) ? CURL_SOCKOPT_ERROR : CURL_SOCKOPT_OK;
    };
    if (curl_easy_setopt(curl.get(), CURLOPT_SOCKOPTFUNCTION, configureSocket) != CURLE_OK)
        fail("Cannot configure control receive buffer");
#endif
    if (curl_easy_perform(curl.get()) != CURLE_OK)
        fail("TLS drain connection failed");
    return curl;
}

void drainControl(const std::string &address, std::size_t warmupBytes, Receiver receiver, auto measureReceive) {
    auto curl = connectTls(address);
    curl_socket_t socket = CURL_SOCKET_BAD;
    if (curl_easy_getinfo(curl.get(), CURLINFO_ACTIVESOCKET, &socket) != CURLE_OK || socket == CURL_SOCKET_BAD)
        fail("Cannot access control TCP socket");
    std::array<char, 65536> buffer;
    std::size_t count = 0;
    auto readTls = [&] {
        std::size_t n = 0;
        const auto code = curl_easy_recv(curl.get(), buffer.data(), 32 * 1024, &n);
        if (code == CURLE_AGAIN)
            return false;
        if (code != CURLE_OK || !n)
            fail("TLS drain read failed");
        count += n;
        return true;
    };
    drain(count, warmupBytes, readTls);
    count = 0;
    auto readTcp = [&] {
        const auto n = recv(socket, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (n == 0)
            fail("Truncated control stream");
        if (n > 0) {
            count += static_cast<std::size_t>(n);
            return true;
        }
#ifdef _WIN32
        if (WSAGetLastError() != WSAEWOULDBLOCK)
#else
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
#endif
            fail("Ciphertext drain failed");
        return false;
    };
    measureReceive([&](std::uint64_t ciphertextBytes) {
        if (receiver == Receiver::Tls)
            drain(count, warmupBytes * batches, readTls);
        else
            drain(count, ciphertextBytes, readTcp);
    });
}

auto acceptServer(SSL_CTX *context, BIO *listener, Receiver receiver) {
    std::unique_ptr<SSL, decltype(&SSL_free)> tls(SSL_new(context), SSL_free);
    if (!tls || BIO_do_accept(listener) <= 0)
        fail("TCP accept failed");
    auto *socket = BIO_pop(listener);
    if (setSocketBuffer(static_cast<curl_socket_t>(BIO_get_fd(socket, nullptr)), SO_SNDBUF))
        fail("Cannot configure server send buffer");
    SSL_set_bio(tls.get(), socket, socket);
    if (SSL_accept(tls.get()) != 1)
        fail("TLS handshake failed");
    if (receiver == Receiver::WebSocket)
        upgrade(tls.get());
    auto *memory = BIO_new(BIO_s_mem());
    if (!memory)
        fail("Cannot allocate TLS record buffer");
    SSL_set0_wbio(tls.get(), memory);
    return tls;
}

std::string prepareRecord(SSL *tls, std::string_view frames) {
    writeTls(tls, frames);
    auto *memory = SSL_get_wbio(tls);
    char *data = nullptr;
    const auto size = BIO_get_mem_data(memory, &data);
    if (size <= 0)
        fail("Missing TLS records");
    std::string record(data, static_cast<std::size_t>(size));
    if (BIO_reset(memory) <= 0)
        fail("Cannot reset TLS record buffer");
    return record;
}

Run measure(SSL_CTX *context, BIO *listener, int serverCpu, const Batch &batch, Receiver receiver, auto receiveClient) {
    std::unique_ptr<SSL, decltype(&SSL_free)> tls(nullptr, SSL_free);
    Clock::time_point start, sent, received;
    std::string protocol;
    std::array<double, batches> writeUs;
    std::uint64_t senderCycles = 0;
    std::uint64_t ciphertextBytes = 0;
    double prepareSeconds = 0;
    std::barrier ready(2, [&]() noexcept {
        start = Clock::now();
    });
    std::jthread server([&] {
        try {
            pinThread(serverCpu);
            tls = acceptServer(context, listener, receiver);
            auto *socket = SSL_get_rbio(tls.get());
            protocol = std::string(SSL_get_version(tls.get())) + " " + SSL_get_cipher_name(tls.get());
            const auto prepareStart = Clock::now();
            std::array<std::string, batches + 1> records;
            for (auto &record : records) {
                record = prepareRecord(tls.get(), batch.frames);
                ciphertextBytes += record.size();
            }
            prepareSeconds = std::chrono::duration<double>(Clock::now() - prepareStart).count();
            ciphertextBytes -= records.front().size();
            sendRecords(socket, records.front());
            ThreadCycles counter;
            ready.arrive_and_wait();
            const auto firstCycle = counter.readCycles();
            for (int i = 0; i < batches; ++i) {
                auto from = Clock::now();
                sendRecords(socket, records[i + 1]);
                writeUs[i] = std::chrono::duration<double, std::micro>(Clock::now() - from).count();
            }
            sent = Clock::now();
            const auto lastCycle = counter.readCycles();
            if (firstCycle && lastCycle >= firstCycle)
                senderCycles = lastCycle - firstCycle;
        } catch (const std::exception &error) {
            fail(error.what());
        }
    });
    ThreadCycles clientCounter;
    std::uint64_t clientCycles = 0;
    auto measureReceive = [&](auto receive) {
        ready.arrive_and_wait();
        const auto first = clientCounter.readCycles();
        receive();
        received = Clock::now();
        const auto last = clientCounter.readCycles();
        if (first && last > first)
            clientCycles = last - first;
    };
    try {
        receiveClient(ciphertextBytes, measureReceive);
    } catch (const std::exception &error) {
        fail(error.what());
    }
    server.join();
    return {
        std::chrono::duration<double>(sent - start).count(),
        std::chrono::duration<double>(received - start).count(),
        prepareSeconds,
        ciphertextBytes,
        protocol,
        writeUs,
        senderCycles,
        clientCycles
    };
}

std::vector<int> configuredCpus(std::size_t count) {
    std::vector cpus{benchmarkCpu("sender_cpu"), benchmarkCpu("client_cpu")};
    if (count == 3)
        cpus.push_back(benchmarkCpu("receiver_cpu"));
#ifdef _WIN32
    DWORD bytes = 0;
    GetLogicalProcessorInformation(nullptr, &bytes);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> cores(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    DWORD_PTR allowed, system;
    if (!GetLogicalProcessorInformation(cores.data(), &bytes) ||
        !GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system))
        fail("Cannot query CPU topology");
    DWORD_PTR selected = 0;
    for (int cpu : cpus) {
        if (static_cast<unsigned>(cpu) >= sizeof(selected) * 8 || !(allowed & (DWORD_PTR{1} << cpu)))
            fail("Configured CPU is outside the allowed affinity mask");
        selected |= DWORD_PTR{1} << cpu;
    }
    const auto distinct = std::ranges::count_if(cores, [&](const auto &core) {
        return core.Relationship == RelationProcessorCore && (core.ProcessorMask & selected);
    });
#else
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed))
        fail("Cannot query CPU affinity");
    std::set<std::string> cores;
    for (int cpu : cpus) {
        if (cpu >= CPU_SETSIZE || !CPU_ISSET(cpu, &allowed))
            fail("Configured CPU is outside the allowed affinity mask");
        std::string list;
        if (!(std::ifstream("/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/topology/thread_siblings_list") >>
              list))
            fail("Cannot query CPU topology");
        cores.insert(list);
    }
    const auto distinct = cores.size();
#endif
    if (static_cast<std::size_t>(distinct) != count)
        fail("Configure a distinct physical core for each active loopback benchmark role");
    return cpus;
}

int runBenchmark(const char *name, auto benchmark, std::size_t cpuCount = 2) try {
#ifdef _WIN32
    if (_putenv_s("no_proxy", "127.0.0.1") != 0)
#else
    if (setenv("no_proxy", "127.0.0.1", 1) != 0)
#endif
        fail("Cannot bypass proxies for loopback");
    initializeNetwork();
    const auto cpus = configuredCpus(cpuCount);
    pinThread(cpus.back());
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);

    if (!context || SSL_CTX_use_certificate_file(context.get(), wsCert, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(context.get(), wsKey, SSL_FILETYPE_PEM) != 1)
        fail("Cannot load loopback certificate/key");

    std::unique_ptr<BIO, decltype(&BIO_free_all)> listener(BIO_new_accept("127.0.0.1:0"), BIO_free_all);

    if (!listener || BIO_do_accept(listener.get()) <= 0 || !BIO_get_accept_port(listener.get()))
        fail("Cannot listen on loopback");

    const auto address = std::string("127.0.0.1:") + BIO_get_accept_port(listener.get());

    std::cout << name << "\nCompiler command: " << compilerCommand << "\nServer CPU " << cpus[0] << ", client CPU "
              << cpus[1];
    if (cpus.size() == 3)
        std::cout << ", consumer CPU " << cpus[2];
    std::cout << "\nWarmup and batch " << batchMessages << " messages, " << messages << " measured per run, " << rounds
              << " rounds per stream\n";

    for (const auto *file : {"UsdMFuturesTrade.tsv", "UsdMFuturesDepth.tsv"})
        benchmark(context.get(), listener.get(), address, cpus, file);

    return 0;
} catch (const std::exception &error) {
    fail(error.what());
}
}
