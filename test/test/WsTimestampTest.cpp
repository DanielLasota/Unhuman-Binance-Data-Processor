#include "core/SRB.hpp"
#include "core/Ws.hpp"
#include "enums/sCfg.hpp"
#include "utils/Runtime.hpp"
#include <openssl/ssl.h>
#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <thread>
#ifdef __linux__
#include <net/if.h>
#endif


namespace {
void require(bool condition, const char *message) {
    if (!condition) {
        std::cout << message << std::endl;
        std::abort();
    }
}

void writeTls(SSL *server, std::string_view bytes) {
    std::size_t written = 0;
    require(
        SSL_write_ex(server, bytes.data(), bytes.size(), &written) == 1 && written == bytes.size(),
        "TLS write failed"
    );
}

void upgrade(SSL *server, BIO *listener) {
    require(BIO_do_accept(listener) > 0, "TCP accept failed");
    auto *socket = BIO_pop(listener);
    SSL_set_bio(server, socket, socket);
    require(SSL_accept(server) == 1, "TLS handshake failed");
    std::string request;
    while (!request.contains("\r\n\r\n")) {
        std::array<char, 1024> bytes;
        std::size_t count = 0;
        require(SSL_read_ex(server, bytes.data(), bytes.size(), &count) == 1 && count, "TLS read failed");
        request.append(bytes.data(), count);
    }
    constexpr std::string_view header = "\r\nSec-WebSocket-Key: ";
    const auto position = request.find(header);
    require(position != std::string::npos, "Missing WebSocket key");
    const auto start = position + header.size();
    const auto key = std::string_view(request).substr(start, request.find("\r\n", start) - start);
    writeTls(
        server,
        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
            websocketAccept(key) + "\r\n\r\n"
    );
}

void checkRead(Ws &client, std::string_view expected, std::uint64_t beforeSend, std::uint64_t beforePoll) {
    bool received = false;
    while (!received) {
        client.poll([&](std::string_view payload, std::uint64_t timestamp) {
            require(!received && payload == expected, "Unexpected message");
            require(timestamp >= beforeSend && timestamp <= epochNs(), "Timestamp outside receive interval");
#ifdef __linux__
            require(timestamp < beforePoll, "Expected kernel time before poll");
#else
            require(timestamp >= beforePoll, "Expected application time during poll");
#endif
            received = true;
        });
    }
}
}

class WsTimestampTest {
    public:
        static void checkResolve() {
            sCfg cfg;
            Ws automatic(
                "wss://stream.binance.com:443/",
                "",
                10,
                cfg.cliIps[apSrbIdx(Market::Spot, StreamType::TradeStream)]
            );
            require(!automatic.resolve, "Empty IP should keep normal resolution");
            cfg.cliIps = {"192.0.2.1", "192.0.2.2", "2001:db8::3", "192.0.2.4", "192.0.2.5", "2001:db8::6"};
            const auto check = [&](Market market, StreamType stream, std::string host, std::string expectedIp) {
                const auto authority = market == Market::Spot ? host + ":443" : host;
                Ws ws("wss://" + authority + "/", "", 10, cfg.cliIps[apSrbIdx(market, stream)]);
                require(ws.resolve && ws.resolve->data == host + ":443:" + expectedIp, "Wrong stream IP");
                require(ws.request.contains("\r\nHost: " + authority + "\r\n"), "Wrong WebSocket Host header");
            };
            check(Market::Spot, StreamType::TradeStream, "stream.binance.com", "192.0.2.1");
            check(Market::Spot, StreamType::DifferenceDepthStream, "stream.binance.com", "192.0.2.4");
            check(Market::UsdMFutures, StreamType::TradeStream, "fstream.binance.com", "192.0.2.2");
            check(Market::UsdMFutures, StreamType::DifferenceDepthStream, "fstream.binance.com", "192.0.2.5");
            check(Market::CoinMFutures, StreamType::TradeStream, "dstream.binance.com", "2001:db8::3");
            check(Market::CoinMFutures, StreamType::DifferenceDepthStream, "dstream.binance.com", "2001:db8::6");
        }

#ifdef __linux__
        static void checkNicTimestamp() {
            scm_timestamping64 timestamps{};
            timestamps.ts[0] = {1800000001, 123};
            require(!wsTimestampNs(&timestamps, false), "Accepted software time without NIC time");
            timestamps.ts[2] = {1800000000, 999999999};
            require(wsTimestampNs(&timestamps, false) == 1800000000999999999ULL, "Wrong NIC time");
            timestamps.ts[2].tv_nsec = 1000000000;
            require(!wsTimestampNs(&timestamps, false), "Accepted invalid NIC time");
        }

        static void checkTls(Ws &client) {
            curl_tlssessioninfo *session = nullptr;
            require(
                curl_easy_getinfo(client.handle, CURLINFO_TLS_SSL_PTR, &session) == CURLE_OK && session &&
                    session->backend == CURLSSLBACKEND_OPENSSL && session->internals,
                "Missing OpenSSL session"
            );
            require(SSL_get_read_ahead(static_cast<SSL *>(session->internals)) == 0, "TLS read-ahead enabled");
        }

        static void checkMissingTimestamp(Ws &client, SSL *server) {
            curl_socket_t socket = CURL_SOCKET_BAD;
            require(
                curl_easy_getinfo(client.handle, CURLINFO_ACTIVESOCKET, &socket) == CURLE_OK &&
                    socket != CURL_SOCKET_BAD,
                "Missing client socket"
            );
            char nic[IF_NAMESIZE]{};
            socklen_t length = sizeof(nic);
            require(
                getsockopt(socket, SOL_SOCKET, SO_BINDTODEVICE, nic, &length) == 0 && std::string_view(nic) == "lo",
                "WebSocket not bound to loopback"
            );
            int flags = 0;
            length = sizeof(flags);
            require(
                getsockopt(socket, SOL_SOCKET, SO_TIMESTAMPING_NEW, &flags, &length) == 0 &&
                    flags == (SOF_TIMESTAMPING_RX_SOFTWARE | SOF_TIMESTAMPING_SOFTWARE),
                "Wrong loopback timestamp flags"
            );
            client.receiveTimestamp.loopback = false;
            require(
                enableWsTimestamp(&client.receiveTimestamp, socket, CURLSOCKTYPE_IPCXN) == CURL_SOCKOPT_OK &&
                    getsockopt(socket, SOL_SOCKET, SO_TIMESTAMPING_NEW, &flags, &length) == 0 &&
                    flags == (SOF_TIMESTAMPING_RX_HARDWARE | SOF_TIMESTAMPING_RAW_HARDWARE),
                "Wrong NIC timestamp flags"
            );
            writeTls(server, "\x81\x03xyz");
            try {
                for (;;) {
                    client.poll([](std::string_view, std::uint64_t) {
                        require(false, "Published a message without a NIC timestamp");
                    });
                }
            } catch (const WsTimestampError &) {
            }
        }
#endif
};

int main() {
    initializeNetwork();
    WsTimestampTest::checkResolve();
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
    require(
        context && SSL_CTX_use_certificate_file(context.get(), wsCert, SSL_FILETYPE_PEM) == 1,
        "Invalid certificate"
    );
    require(SSL_CTX_use_PrivateKey_file(context.get(), wsKey, SSL_FILETYPE_PEM) == 1, "Invalid private key");
    std::unique_ptr<SSL, decltype(&SSL_free)> server(SSL_new(context.get()), SSL_free);
    std::unique_ptr<BIO, decltype(&BIO_free_all)> listener(BIO_new_accept("127.0.0.1:0"), BIO_free_all);
    require(
        server && listener && BIO_do_accept(listener.get()) > 0 && BIO_get_accept_port(listener.get()),
        "Cannot listen on loopback"
    );
    sCfg cfg;
#ifdef __linux__
    cfg.wsNic = "lo";
#endif
    Ws client(std::string("wss://127.0.0.1:") + BIO_get_accept_port(listener.get()), wsCert, 10, {}, cfg.wsNic);
    std::string peerIp;
    client.onOpen = [&](std::string_view ip) { peerIp = ip; };
    std::jthread handshake(upgrade, server.get(), listener.get());
    while (!client.isOpen())
        client.poll([](std::string_view, std::uint64_t) {
            require(false, "Unexpected message during upgrade");
        });
    handshake.join();
    require(peerIp == "127.0.0.1", "Incorrect WebSocket peer IP");

#ifdef __linux__
    WsTimestampTest::checkNicTimestamp();
    WsTimestampTest::checkTls(client);
#endif
    auto delayedRead = [&](std::string_view frames, std::string_view expected) {
        const auto beforeSend = epochNs();
        writeTls(server.get(), frames);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        checkRead(client, expected, beforeSend, epochNs());
    };
    delayedRead("\x81\x03one\x01\x02tw", "one");
    delayedRead("\x80\x01o", "two");

    constexpr std::array<std::string_view, 3> records{"\x81\x03red", "\x81\x05green", "\x81\x04pink"};
    std::array<std::uint64_t, records.size()> sent;
    for (std::size_t i = 0; i < records.size(); ++i) {
        sent[i] = epochNs();
        writeTls(server.get(), records[i]);
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
    }
    const auto beforePoll = epochNs();
    std::size_t count = 0;
    while (count < records.size()) {
        client.poll([&](std::string_view payload, std::uint64_t timestamp) {
            require(count < records.size() && payload == records[count].substr(2), "Wrong TLS record order");
            require(timestamp >= sent[count] && timestamp <= epochNs(), "Stale timestamp in backlog");
#ifdef __linux__
            require(timestamp < beforePoll, "Missing kernel timestamp in backlog");
#else
            require(timestamp >= beforePoll, "Missing application timestamp in backlog");
#endif
            ++count;
        });
    }
#ifdef __linux__
    WsTimestampTest::checkMissingTimestamp(client, server.get());
#endif
}
