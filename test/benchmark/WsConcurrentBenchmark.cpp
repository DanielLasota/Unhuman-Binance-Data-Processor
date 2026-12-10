#include "CompilerInfo.hpp"
#include "core/WebSocket.hpp"
#include "utils/Runtime.hpp"
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <algorithm>
#include <array>
#include <barrier>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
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
    std::cerr << "WsConcurrentBenchmark failed: " << message << '\n';
    ERR_print_errors_fp(stderr);
    std::exit(EXIT_FAILURE);
}

struct Batch {
        std::string frames;
        std::size_t payloadBytes = 0;
};

Batch loadBatch(const char *file) {
    std::ifstream input(std::filesystem::path(wsFixtureDir) / file);
    Batch batch;
    std::string payload;
    for (std::size_t i = 0; i < batchMessages; ++i) {
        std::uint64_t ts;
        if (!(input >> ts) || input.get() != '\t' || !std::getline(input, payload) || payload.empty())
            fail("Invalid or missing benchmark record");
        const std::uint64_t size = payload.size();
        batch.frames += static_cast<char>(0x81);
        if (size < 126)
            batch.frames += static_cast<char>(size);
        else {
            const int lengthBytes = size <= 65535 ? 2 : 8;
            batch.frames += static_cast<char>(lengthBytes == 2 ? 126 : 127);
            for (int i = lengthBytes - 1; i >= 0; --i)
                batch.frames += static_cast<char>((size >> (8 * i)) & 255);
        }
        batch.frames += payload;
        batch.payloadBytes += size;
    }
    if (input.peek() != std::char_traits<char>::eof())
        fail("Unexpected extra benchmark record");
    return batch;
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

enum class Receiver { WebSocket, Tls, Tcp };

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

void drainControl(
    const std::string &address,
    std::size_t warmupBytes,
    Receiver receiver,
    const std::uint64_t &ciphertextBytes,
    auto measureReceive
) {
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
    measureReceive([&] {
        if (receiver == Receiver::Tls)
            drain(count, warmupBytes * batches, readTls);
        else
            drain(count, ciphertextBytes, readTcp);
    });
}

Run measure(
    SSL_CTX *context,
    BIO *listener,
    const std::string &address,
    int serverCpu,
    const Batch &batch,
    Receiver receiver
) {
    std::unique_ptr<SSL, decltype(&SSL_free)> tls(SSL_new(context), SSL_free);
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
            if (!tls || BIO_do_accept(listener) <= 0)
                fail("TCP accept failed");
            auto *socket = BIO_pop(listener);
            if (setSocketBuffer(static_cast<curl_socket_t>(BIO_get_fd(socket, nullptr)), SO_SNDBUF))
                fail("Cannot configure server send buffer");
            SSL_set_bio(tls.get(), socket, socket);
            if (SSL_accept(tls.get()) != 1)
                fail("TLS handshake failed");
            protocol = std::string(SSL_get_version(tls.get())) + " " + SSL_get_cipher_name(tls.get());
            if (receiver == Receiver::WebSocket)
                upgrade(tls.get());
            auto *memory = BIO_new(BIO_s_mem());
            if (!memory)
                fail("Cannot allocate TLS record buffer");
            SSL_set0_wbio(tls.get(), memory);
            const auto prepareStart = Clock::now();
            std::array<std::string, batches + 1> records;
            for (auto &record : records) {
                writeTls(tls.get(), batch.frames);
                char *data = nullptr;
                const auto size = BIO_get_mem_data(memory, &data);
                if (size <= 0)
                    fail("Missing TLS records");
                record.assign(data, static_cast<std::size_t>(size));
                ciphertextBytes += record.size();
                if (BIO_reset(memory) <= 0)
                    fail("Cannot reset TLS record buffer");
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
        if (receiver != Receiver::WebSocket) {
            drainControl(address, batch.frames.size(), receiver, ciphertextBytes, measureReceive);
        } else {
            std::size_t count = 0;
            WebSocket ws("wss://" + address, wsCert, 15);
            const WebSocket::MessageHandler handler = [&](std::string_view, std::uint64_t) {
                ++count;
            };
            auto poll = [&] {
                return ws.poll(handler);
            };
            drain(count, batchMessages, poll);
            count = 0;
            measureReceive([&] {
                drain(count, messages, poll);
            });
        }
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

void benchmark(SSL_CTX *context, BIO *listener, const std::string &address, int serverCpu, const char *file) {
    const auto batch = loadBatch(file);
    double sendTime = 0, wsTime = 0, tlsTime = 0, rawTime = 0, prepareTime = 0;
    std::array<double, rounds> rates, senderTimes;
    std::vector<double> writeUs;
    constexpr std::array modes{Receiver::WebSocket, Receiver::Tls, Receiver::Tcp};
    std::array<std::uint64_t, 4> cycles{};
    std::array<int, 4> cycleSamples{};
    int faster = 0;
    for (int i = 0; i < rounds; ++i) {
        std::array<Run, modes.size()> runs;
        for (std::size_t j = 0; j < modes.size(); ++j) {
            const auto index = (i + j) % modes.size();
            runs[index] = measure(context, listener, address, serverCpu, batch, modes[index]);
        }
        const auto &[ws, tls, raw] = runs;
        if (ws.protocol != raw.protocol || ws.protocol != tls.protocol)
            fail("WS and controls negotiated different TLS parameters");
        const std::array samples{ws.clientCycles, tls.clientCycles, raw.clientCycles, ws.senderCycles};
        for (std::size_t j = 0; j < samples.size(); ++j) {
            cycles[j] += samples[j];
            cycleSamples[j] += samples[j] != 0;
        }
        if (i == 0)
            std::cout << '\n'
                      << file << " (" << ws.protocol << "), prepared TLS records " << ws.ciphertextBytes / 1048576.0
                      << " MiB\n";
        writeUs.insert(writeUs.end(), ws.writeUs.begin(), ws.writeUs.end());
        prepareTime += ws.prepareSeconds;
        tlsTime += tls.receiverSeconds;
        rates[i] = messages / ws.receiverSeconds / 1e6;
        wsTime += ws.receiverSeconds;
        senderTimes[i] = ws.senderSeconds;
        sendTime += ws.senderSeconds;
        rawTime += raw.receiverSeconds;
        faster += raw.receiverSeconds < ws.receiverSeconds;
    }
    std::ranges::sort(writeUs);
    const auto orderedRates = rates;
    std::ranges::sort(rates);
    const auto medianIndex = std::ranges::find(orderedRates, rates[rounds / 2]) - orderedRates.begin();
    const double millions = rounds * messages / 1e6;
    std::cout << std::fixed << std::setprecision(3) << "WS avg                 " << millions / wsTime << " Mmsg/s\n"
              << "WS elapsed / message   " << wsTime * 1000 / millions << " ns/msg\n"
              << "TLS-only avg           " << millions / tlsTime << " Mmsg/s\n"
              << "TLS-only elapsed / msg " << tlsTime * 1000 / millions << " ns/msg\n"
              << "WS min / median / max  " << rates.front() << " / " << rates[rounds / 2] << " / " << rates.back()
              << " Mmsg/s\n"
              << "Average payload        " << static_cast<double>(batch.payloadBytes) / batchMessages << " B\n"
              << "T1 last TCP write - T0 " << senderTimes[medianIndex] * 1000 << " ms (median WS run)\n"
              << "T2 last poll - T0      " << messages / (rates[rounds / 2] * 1000) << " ms (median WS run)\n"
              << "Sender elapsed/message " << sendTime * 1000 / millions << " ns/msg\n"
              << "TCP write samples      " << writeUs.size() << " batches\n"
              << "TCP write p50/p99/p99.9 " << writeUs[(writeUs.size() - 1) / 2] << " / "
              << writeUs[(writeUs.size() * 99 + 99) / 100 - 1] << " / "
              << writeUs[(writeUs.size() * 999 + 999) / 1000 - 1] << " us/batch\n"
              << "TLS preparation/run    " << prepareTime * 1000 / rounds << " ms (before T0)\n"
              << "WS payload throughput  "
              << rounds * batches * static_cast<double>(batch.payloadBytes) / wsTime / 1048576 << " MiB/s\n"
              << "Sender avg (TCP write) " << millions / sendTime << " Mmsg/s\n"
              << "Sender capacity (TCP drain) " << millions / rawTime << " Mmsg/s\n"
              << "Sender capacity / WS   " << wsTime / rawTime << "x, control faster in " << faster << '/' << rounds
              << " rounds\n";
    constexpr std::array labels{"WS client", "TLS-only client", "Raw TCP client", "WS sender"};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        std::cout << labels[i] << " cycles/message  ";
        if (cycleSamples[i] == rounds)
            std::cout << static_cast<double>(cycles[i]) / (messages * rounds) << '\n';
        else
            std::cout << "unavailable\n";
    }
}
}

int main() try {
    initializeNetwork();
    constexpr auto serverCpu = 0;
    constexpr auto clientCpu = 2;

    pinThread(clientCpu);
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);

    if (!context || SSL_CTX_use_certificate_file(context.get(), wsCert, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(context.get(), wsKey, SSL_FILETYPE_PEM) != 1)
        fail("Cannot load loopback certificate/key");

    std::unique_ptr<BIO, decltype(&BIO_free_all)> listener(BIO_new_accept("127.0.0.1:0"), BIO_free_all);

    if (!listener || BIO_do_accept(listener.get()) <= 0 || !BIO_get_accept_port(listener.get()))
        fail("Cannot listen on loopback");

    const auto address = std::string("127.0.0.1:") + BIO_get_accept_port(listener.get());

    std::cout << "Compiler command (CMake, WsConcurrentBenchmark.cpp):" << compilerCommand
              << "\nConcurrent Secure WebSocket Benchmark\nServer CPU " << serverCpu << ", client CPU " << clientCpu
              << "\nWarmup and batch " << batchMessages << " messages, " << messages << " measured per run, " << rounds
              << " rounds per stream (WS, TLS-only, raw TCP)\n";

    for (const auto *file : {"UsdMFuturesTrade.tsv", "UsdMFuturesDepth.tsv"})
        benchmark(context.get(), listener.get(), address, serverCpu, file);

} catch (const std::exception &error) {
    fail(error.what());
}
