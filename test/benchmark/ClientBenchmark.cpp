#include "core/Client.hpp"
#include "CompilerInfo.hpp"
#include "utils/Runtime.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <thread>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif


namespace {
constexpr std::size_t messageCount = 10000000;
constexpr std::size_t warmupCount = 100000;
constexpr std::size_t payloadBytes = 224;
constexpr std::size_t frameBytes = payloadBytes + 4;

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr auto invalidSocket = INVALID_SOCKET;
#else
using SocketHandle = int;
constexpr auto invalidSocket = -1;
#endif

class Socket {
    public:
        explicit Socket(SocketHandle handle):
            handle(handle) {
            if (handle == invalidSocket)
                throw std::runtime_error("Benchmark socket creation failed");
#ifdef _WIN32
            DWORD timeout = 5000;
#else
            timeval timeout{5, 0};
#endif
            if (setsockopt(
                    handle,
                    SOL_SOCKET,
                    SO_SNDTIMEO,
                    reinterpret_cast<const char *>(&timeout),
                    sizeof(timeout)
                ) ||
                setsockopt(
                    handle,
                    SOL_SOCKET,
                    SO_RCVTIMEO,
                    reinterpret_cast<const char *>(&timeout),
                    sizeof(timeout)
                )) {
                close();
                throw std::runtime_error("Benchmark socket timeout setup failed");
            }
        }
        ~Socket() {
            close();
        }
        Socket(const Socket &) = delete;
        Socket &operator=(const Socket &) = delete;
        const SocketHandle handle;

    private:
        void close() const {
#ifdef _WIN32
            closesocket(handle);
#else
            ::close(handle);
#endif
        }
};

void sendAll(const Socket &socket, std::string_view bytes, std::stop_token stop) {
    while (!bytes.empty()) {
        if (stop.stop_requested())
            return;
        auto length = static_cast<int>(std::min<std::size_t>(bytes.size(), 65536));
#ifdef _WIN32
        auto sent = send(socket.handle, bytes.data(), length, 0);
#else
        auto sent = send(socket.handle, bytes.data(), length, MSG_NOSIGNAL);
#endif
        if (sent <= 0)
            throw std::runtime_error("Benchmark sender failed or timed out");
        bytes.remove_prefix(static_cast<std::size_t>(sent));
    }
}

std::string prepareFrames() {
    std::string payload =
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1700000000000000,"s":"BTCUSDT","t":10000000,"p":"68000.12000000","q":"0.00100000","T":1700000000000000,"m":false,"M":true}})";
    auto idOffset = payload.find("10000000");
    payload.resize(payloadBytes, ' ');
    std::string frames;
    frames.reserve(messageCount * frameBytes);
    const std::array<char, 4> header{static_cast<char>(0x81), 126, 0, static_cast<char>(payloadBytes)};
    for (std::size_t i = 0; i < messageCount; ++i) {
        auto result = std::to_chars(payload.data() + idOffset, payload.data() + idOffset + 8, 10000000 + i);
        if (result.ec != std::errc{})
            throw std::runtime_error("Benchmark message ID does not fit");
        frames.append(header.data(), header.size());
        frames.append(payload);
    }
    return frames;
}
}

class ClientBenchmark {
    public:
        static double run(const std::string &frames, std::size_t count) {
            auto recordBytes = SRB::metaSize + payloadBytes;
            auto expectedBytes = count * recordBytes;
            auto capacity = std::bit_ceil(expectedBytes);
            SRB ring(capacity);
            sCfg sCfg;
            sCfg.srbCapacityBytes = 16 * 1024 * 1024;
            sCfg.connTimeOutS = 15;
            sCfg.uploadRetryIntervalS = 5;
            sCfg.emergencyRetryIntervalS = 3600;
            sCfg.downstreamCpu = 10;
            sCfg.cliCpus = {14, 0, 12, 6, 2, 4};
            Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            address.sin_port = 0;
            if (bind(listener.handle, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) ||
                listen(listener.handle, 1))
                throw std::runtime_error("Benchmark loopback listen failed");
#ifdef _WIN32
            int addressLength = sizeof(address);
#else
            socklen_t addressLength = sizeof(address);
#endif
            if (getsockname(listener.handle, reinterpret_cast<sockaddr *>(&address), &addressLength))
                throw std::runtime_error("Benchmark loopback port lookup failed");
            std::mutex mutex;
            Client client(AssetParams{Market::Spot, StreamType::TradeStream, {"btcusdt"}, {}}, false, ring, sCfg);
            client.url = "ws://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/benchmark";
            FailureState failure;
            std::atomic<bool> start{false};
            std::jthread sender([&](std::stop_token stop) {
                try {
                    fd_set readable;
                    FD_ZERO(&readable);
                    FD_SET(listener.handle, &readable);
                    timeval timeout{10, 0};
#ifdef _WIN32
                    auto ready = select(0, &readable, nullptr, nullptr, &timeout);
#else
                    auto ready = select(listener.handle + 1, &readable, nullptr, nullptr, &timeout);
#endif
                    if (ready <= 0)
                        throw std::runtime_error("Benchmark accept timed out");
                    Socket connection(accept(listener.handle, nullptr, nullptr));
                    std::string request;
                    std::array<char, 2048> bytes;
                    while (request.find("\r\n\r\n") == std::string::npos) {
                        auto received = recv(connection.handle, bytes.data(), static_cast<int>(bytes.size()), 0);
                        if (received <= 0 || request.size() > 16384)
                            throw std::runtime_error("Benchmark handshake failed");
                        request.append(bytes.data(), static_cast<std::size_t>(received));
                    }
                    constexpr std::string_view keyHeader = "Sec-WebSocket-Key: ";
                    auto keyStart = request.find(keyHeader);
                    if (keyStart == std::string::npos)
                        throw std::runtime_error("Benchmark handshake key missing");
                    keyStart += keyHeader.size();
                    auto keyEnd = request.find("\r\n", keyStart);
                    auto response =
                        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                        websocketAccept(std::string_view(request).substr(keyStart, keyEnd - keyStart)) + "\r\n\r\n";
                    sendAll(connection, response, stop);
                    while (!start.load(std::memory_order_acquire) && !stop.stop_requested())
                        std::this_thread::yield();
                    sendAll(connection, std::string_view(frames).substr(0, count * frameBytes), stop);
                    while (!stop.stop_requested())
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                } catch (...) {
                    failure.capture();
                }
            });
            client.run(mutex);
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            while (!client.isOpen()) {
                failure.rethrow();
                if (std::chrono::steady_clock::now() >= deadline)
                    throw std::runtime_error("Benchmark client handshake timed out");
                client.rethrowIfFailed();
                std::this_thread::yield();
            }
            auto begin = std::chrono::steady_clock::now();
            start.store(true, std::memory_order_release);
            std::size_t polls = 0;
            while (ring.write.load(std::memory_order_acquire) < expectedBytes) {
                client.rethrowIfFailed();
                std::this_thread::yield();
                if (failure.failed())
                    failure.rethrow();
                if (++polls % 1024 == 0 && std::chrono::steady_clock::now() - begin > std::chrono::minutes(5))
                    throw std::runtime_error("Benchmark client receive timed out");
            }
            auto end = std::chrono::steady_clock::now();
            client.close();
            sender.request_stop();
            sender.join();
            failure.rethrow();
            if (ring.write.load() != expectedBytes)
                throw std::runtime_error("Benchmark published byte count mismatch");
            ring.close();
            std::string msg;
            std::uint64_t ts = 0;
            bool cid = false;
            msg.reserve(payloadBytes);
            for (std::size_t i = 0; i < count; ++i) {
                auto expected = std::string_view(frames).substr(i * frameBytes + 4, payloadBytes);
                if (!ring.getNowait(msg, ts, cid) || msg != expected || cid || !ts)
                    throw std::runtime_error("Benchmark record integrity/order mismatch at " + std::to_string(i));
            }
            if (ring.getNowait(msg, ts, cid) || !ring.empty())
                throw std::runtime_error("Benchmark final drain mismatch");
            return std::chrono::duration<double>(end - begin).count();
        }
};

int main() try {
    std::cout << "Compiler command (CMake, ClientBenchmark.cpp):" << compilerCommand << '\n' << std::flush;
    initializeNetwork();
    std::cout << "Client benchmark: loopback TCP -> WebSocket -> Client::poll -> successful SRB putNowait\n"
              << "No TLS, TQ/DDQ or concurrent SRB consumer; Client worker uses configured CPU affinity.\n"
              << "Prepared unique trade messages: " << messageCount << "; payload bytes/message: " << payloadBytes
              << '\n'
              << "Timing includes local delivery; excludes preparation, allocation, handshake and verification.\n"
              << "Memory: approximately 6.2 GiB (prepared frames + 4 GiB SRB). Run Release without debugger.\n"
              << std::flush;
    const auto frames = prepareFrames();
    ClientBenchmark::run(frames, warmupCount);
    std::cout << "Warmup verified: " << warmupCount << " messages\n" << std::flush;
    std::array<double, 3> seconds;
    for (std::size_t i = 0; i < seconds.size(); ++i) {
        seconds[i] = ClientBenchmark::run(frames, messageCount);
        std::cout << std::fixed << std::setprecision(6) << "Run " << i + 1 << ": verified=" << messageCount
                  << " dropped=0 seconds=" << seconds[i] << " msg/s=" << messageCount / seconds[i]
                  << " payloadMiB/s=" << messageCount * payloadBytes / seconds[i] / (1024 * 1024) << '\n'
                  << std::flush;
    }
    std::ranges::sort(seconds);
    const auto mean = std::accumulate(seconds.begin(), seconds.end(), 0.0) / seconds.size();
    std::cout << "Median seconds=" << seconds[1] << " msg/s=" << messageCount / seconds[1]
              << " minSeconds=" << seconds.front() << " maxSeconds=" << seconds.back() << " meanSeconds=" << mean
              << '\n'
              << "Per put (delivery time / " << messageCount << ") [ns]: median=" << seconds[1] * 1e9 / messageCount
              << " min=" << seconds.front() * 1e9 / messageCount << " max=" << seconds.back() * 1e9 / messageCount
              << " mean=" << mean * 1e9 / messageCount << '\n';
} catch (const std::exception &error) {
    std::cout << "Client benchmark failed: " << error.what() << '\n';
    return 1;
}
