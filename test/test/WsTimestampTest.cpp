#include "core/LatencyWindow.hpp"
#include "core/Ws.hpp"
#ifdef __linux__
#include "core/LinuxRecorder.hpp"
#endif
#include "utils/Runtime.hpp"
#include <openssl/ssl.h>
#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <sstream>
#include <thread>


namespace {
void require(bool condition, const char *message) {
    if (!condition) {
        std::cout << message << std::endl;
        std::abort();
    }
}

void checkLatency() {
    FlightRecorder::LatencyWindow window;
    constexpr auto kernelNs = 1797482515444000000ULL;
    constexpr std::string_view trade = R"({"data":{"e":"trade","E":1797482515376,"T":1797482515375}})";
    require(window.observe(trade, false, kernelNs, 12, 14), "Missing latency trigger");
    require(!window.observe(trade, false, kernelNs, 16, 18), "Repeated latency trigger");
    require(window.elevated == 2, "Missing elevated observations");
    require(window.maxLagNs == 68000000 && window.maxExchangeNs == 1000000, "Invalid futures lag");
    require(window.peakReturnedNs == 12 && window.peakPlaintextNs == 14, "Inconsistent peak");
    require(!window.observe("{}", false, kernelNs, 0, 0), "Missing event triggered");
    require(!window.observe(trade, true, kernelNs, 0, 0), "Wrong timestamp unit accepted");
    require(window.messages == 4 && window.events == 2 && window.transactions == 2, "Invalid sample counts");
    require(window.bytes == 3 * trade.size() + 2, "Invalid sample bytes");
    window = {};
    window.observe(R"({"E":1797482515444001})", true, kernelNs + 5, 0, 0);
    require(window.minLagNs == -995 && window.maxLagNs == -995 && !window.transactions, "Signed Spot lag");
    window.observe(R"({"E":9999999999999999})", true, kernelNs, 0, 0);
    require(window.events == 1, "Oversized event accepted");
    require(window.packet(2, false)[12] == static_cast<std::uint64_t>(-995), "Signed lag encoding");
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
        static void checkDiagnostics() {
            Ws ws("ws://127.0.0.1:1", {}, 5, "test");
            require(quotedNetworkDetail("\r\n\x1b\"\\") == "\"\\r\\n\\x1b\\\"\\\\\"", "Unsafe network detail");
            ws.state = Ws::State::Open;
            ws.input = "\x81";
            require(ws.diagnostics().contains("frameHeaderComplete=false"), "Short header");
            ws.input = std::string("\x81\x7e\x01\x1f", 4) + std::string(37, 'x');
            const auto incomplete = ws.diagnostics();
            require(incomplete.contains("frameExpectedPayloadBytes=287"), "Extended frame length");
            require(incomplete.contains("frameReceivedPayloadBytes=37"), "Received frame length");
            require(incomplete.contains("frameMissingPayloadBytes=250"), "Missing frame length");
            require(!incomplete.contains("xxxx"), "Leaked frame content");
            ws.input = std::string("\x82\x7f\0\0\0\0\0\x01\0\0", 10);
            require(ws.diagnostics().contains("frameMissingPayloadBytes=65536"), "64-bit frame length");
            ws.input = "\x89\x02hi";
            ws.parseFrames({}, 42);
            require(ws.lastPingNs == 42 && ws.pongEnd && ws.pongQueuedNs && !ws.pongSentNs, "Pong not pending");
            ws.output.clear();
            ws.pongEnd = 0;
            ws.input = "\x01\x03xyz\x88\x06\x03\xe9"
                       "bye\n";
            std::ostringstream log;
            auto *previous = std::cout.rdbuf(log.rdbuf());
            ws.parseFrames({}, 1);
            std::cout.rdbuf(previous);
            const auto line = log.str();
            require(line.contains("Z test Peer close closeCode=1001 closeReason=\"bye\\n\""), "Missing close details");
            require(line.find('\n') == line.size() - 1, "Multiline peer close log");
            require(line.contains("state=Open inputSize=13 inputCapacity="), "Missing input details");
            require(line.contains("fragmentsSize=3 fragmentsCapacity="), "Missing fragment details");
            require(line.contains("outputSize=0 outputCapacity="), "Missing output details");
            require(line.contains("peerCloseCode=1001"), "Peer close not retained");
            require(!line.contains("xyz"), "Message payload logged");
            ws.output.resize(65536);
            try {
                ws.sendFrame(10, "x");
                require(false, "Output overflow accepted");
            } catch (const std::runtime_error &error) {
                require(std::string_view(error.what()).contains("outputLimit=65536"), "Missing output limit");
                require(ws.diagnostics().contains("outputSize=65536"), "Missing output size");
            }
            const auto details = curlFailure(ws.handle, "curl_easy_recv", CURLE_RECV_ERROR);
            require(details.contains("operation=curl_easy_recv curlCode=56 curlError="), "Missing curl details");
        }

#ifdef __linux__
        static void checkTls(Ws &client) {
            curl_tlssessioninfo *session = nullptr;
            require(
                curl_easy_getinfo(client.handle, CURLINFO_TLS_SSL_PTR, &session) == CURLE_OK && session &&
                    session->backend == CURLSSLBACKEND_OPENSSL && session->internals,
                "Missing OpenSSL session"
            );
            require(SSL_get_read_ahead(static_cast<SSL *>(session->internals)) == 0, "TLS read-ahead enabled");
            const auto details = client.diagnostics();
            require(details.contains("tlsVersion=TLS") && details.contains("cipher="), "TLS parameters missing");
            require(details.contains("tlsTracing=true"), "TLS alert callback missing");
            require(details.contains("tcpState=1 "), "TCP state missing");
            require(details.contains("socketCookie=") && !details.contains("socketCookie=unknown"), "Missing cookie");
            require(details.contains("remoteIp=127.0.0.1 "), "Missing peer");
        }

        static void checkStages(const Ws &client, std::uint64_t kernelNs, std::uint64_t beforePoll) {
            require(client.receiveTimestamp.ns == kernelNs, "Mismatched receive timestamp");
            require(client.receiveTimestamp.returnedNs >= beforePoll, "Missing recvmsg return timestamp");
            require(client.plaintextNs >= client.receiveTimestamp.returnedNs, "Missing plaintext timestamp");
            FlightRecorder::LatencyWindow window;
            window.kernelNs = kernelNs;
            window.returnedNs = client.receiveTimestamp.returnedNs;
            window.plaintextNs = client.plaintextNs;
            window.frameNs = epochNs();
            window.position = 400;
            const auto payload = std::format(R"({{"E":{}}})", kernelNs / 1000000 - 68);
            window.observe(payload, false, kernelNs, window.returnedNs, window.plaintextNs);
            FlightRecorder::sendSample(window.packet(2, false));
            FlightRecorder::sendSample(std::array<std::uint64_t, 6>{'F', 2, kernelNs, 400, epochNs(), 0});
        }

        static void checkMissingTimestamp(Ws &client, SSL *server) {
            curl_socket_t socket = CURL_SOCKET_BAD;
            require(
                curl_easy_getinfo(client.handle, CURLINFO_ACTIVESOCKET, &socket) == CURLE_OK &&
                    socket != CURL_SOCKET_BAD,
                "Missing client socket"
            );
            int enabled = 0;
            socklen_t length = sizeof(enabled);
            require(
                getsockopt(socket, SOL_SOCKET, SO_TIMESTAMPNS_NEW, &enabled, &length) == 0 && enabled,
                "SO_TIMESTAMPNS_NEW is disabled"
            );
            enabled = 0;
            require(
                setsockopt(socket, SOL_SOCKET, SO_TIMESTAMPNS_NEW, &enabled, sizeof(enabled)) == 0,
                "Cannot disable timestamping"
            );
            writeTls(server, "\x81\x03xyz");
            try {
                for (;;) {
                    client.poll([](std::string_view, std::uint64_t) {
                        require(false, "Published a message without a kernel timestamp");
                    });
                }
            } catch (const WsTimestampError &) {
            }
        }
#endif
};

int main() {
#ifdef __linux__
    std::unique_ptr<LinuxRecorder> recorder;
    if (std::getenv("UBDP_LOOPBACK_RECORDER"))
        recorder = std::make_unique<LinuxRecorder>();
#endif
    initializeNetwork();
    checkLatency();
    WsTimestampTest::checkDiagnostics();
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
    const std::string address = std::string("127.0.0.1:") + BIO_get_accept_port(listener.get());
    std::jthread httpServer([&] {
        require(BIO_do_accept(listener.get()) > 0, "HTTP accept failed");
        std::unique_ptr<BIO, decltype(&BIO_free_all)> socket(BIO_pop(listener.get()), BIO_free_all);
        std::string request;
        while (!request.contains("\r\n\r\n")) {
            std::array<char, 1024> bytes;
            const auto count = BIO_read(socket.get(), bytes.data(), static_cast<int>(bytes.size()));
            require(count > 0, "HTTP read failed");
            request.append(bytes.data(), count);
        }
        constexpr char reply[] = "HTTP/1.1 503 Unavailable\r\nContent-Length: 6\r\nConnection: close\r\n\r\nsecret";
        constexpr int length = sizeof(reply) - 1;
        require(BIO_write(socket.get(), reply, length) == length, "HTTP write failed");
    });
    try {
        httpRequest("http://" + address + "/private", "PUT", {}, {"Authorization: private"}, {}, 5);
        require(false, "HTTP failure accepted");
    } catch (const std::runtime_error &error) {
        const std::string_view details(error.what());
        require(
            details.contains("httpStatus=503 operation=curl_easy_perform curlCode=0 curlError="),
            "Missing HTTP details"
        );
        require(!details.contains("secret") && !details.contains("private"), "HTTP request or body logged");
    }
    httpServer.join();
    Ws client("wss://" + address, wsCert, 10, "test");
    std::jthread handshake(upgrade, server.get(), listener.get());
    while (!client.isOpen())
        client.poll([](std::string_view, std::uint64_t) {
            require(false, "Unexpected message during upgrade");
        });
    handshake.join();

#ifdef __linux__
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
            if (recorder && !count)
                WsTimestampTest::checkStages(client, timestamp, beforePoll);
#else
            require(timestamp >= beforePoll, "Missing application timestamp in backlog");
#endif
            ++count;
        });
    }
#ifdef __linux__
    WsTimestampTest::checkMissingTimestamp(client, server.get());
#endif
    std::unique_ptr<SSL, decltype(&SSL_free)> closing(SSL_new(context.get()), SSL_free);
    Ws interrupted("wss://" + address, wsCert, 5, "interrupted");
    std::jthread peer(upgrade, closing.get(), listener.get());
    while (!interrupted.isOpen())
        interrupted.poll({});
    peer.join();
    writeTls(closing.get(), "\x89\x02hi\x81\x0aprivate");
    while (!interrupted.diagnostics().contains("frameMissingPayloadBytes=3"))
        interrupted.poll({});
    const auto pending = interrupted.diagnostics();
    require(pending.contains("pongPending=false") && !pending.contains("pongSentNs=0 "), "Pong not flushed");
    require(!pending.contains("private"), "Pending payload exposed");
    require(SSL_shutdown(closing.get()) >= 0, "TLS shutdown failed");
    try {
        while (true)
            interrupted.poll({});
    } catch (const std::runtime_error &error) {
        require(std::string_view(error.what()).contains("curl_easy_recv"), "Missing read failure");
        const auto failure = interrupted.diagnostics();
        require(failure.contains("frameMissingPayloadBytes=3"), "Missing truncated frame at EOF");
        require(failure.contains("peerCloseCode=-1"), "Unexpected WebSocket Close");
#ifdef __linux__
        require(failure.contains("tlsRxAlert=256 "), "Inbound TLS close_notify missing");
        if (recorder)
            require(FlightRecorder::emit("failure", "interrupted", failure), "Recorder channel failed");
#endif
    }
}
