#include "core/Ws.hpp"
#include "utils/Runtime.hpp"
#include <openssl/ssl.h>
#include <array>
#include <cassert>
#include <memory>
#include <thread>


namespace {
void writeTls(SSL *server, std::string_view bytes) {
    std::size_t written = 0;
    assert(SSL_write_ex(server, bytes.data(), bytes.size(), &written) == 1 && written == bytes.size());
}

void upgrade(SSL *server, BIO *listener) {
    assert(BIO_do_accept(listener) > 0);
    auto *socket = BIO_pop(listener);
    SSL_set_bio(server, socket, socket);
    assert(SSL_accept(server) == 1);
    std::string request;
    while (!request.contains("\r\n\r\n")) {
        std::array<char, 1024> bytes;
        std::size_t count = 0;
        assert(SSL_read_ex(server, bytes.data(), bytes.size(), &count) == 1 && count);
        request.append(bytes.data(), count);
    }
    constexpr std::string_view header = "\r\nSec-WebSocket-Key: ";
    const auto position = request.find(header);
    assert(position != std::string::npos);
    const auto start = position + header.size();
    const auto key = std::string_view(request).substr(start, request.find("\r\n", start) - start);
    writeTls(
        server,
        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
            websocketAccept(key) + "\r\n\r\n"
    );
}
}

int main() {
    initializeNetwork();
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
    assert(context && SSL_CTX_use_certificate_file(context.get(), wsCert, SSL_FILETYPE_PEM) == 1);
    assert(SSL_CTX_use_PrivateKey_file(context.get(), wsKey, SSL_FILETYPE_PEM) == 1);
    std::unique_ptr<SSL, decltype(&SSL_free)> server(SSL_new(context.get()), SSL_free);
    std::unique_ptr<BIO, decltype(&BIO_free_all)> listener(BIO_new_accept("127.0.0.1:0"), BIO_free_all);
    assert(server && listener && BIO_do_accept(listener.get()) > 0 && BIO_get_accept_port(listener.get()));
    Ws client(std::string("wss://127.0.0.1:") + BIO_get_accept_port(listener.get()), wsCert, 10);
    std::jthread handshake(upgrade, server.get(), listener.get());
    while (!client.isOpen())
        client.poll([](std::string_view, std::uint64_t) {
            assert(false);
        });
    handshake.join();

    auto checkRead = [&](std::string_view frames, std::string_view expected) {
        const auto beforeSend = epochNs();
        writeTls(server.get(), frames);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const auto beforePoll = epochNs();
        bool received = false;
        while (!received) {
            client.poll([&](std::string_view payload, std::uint64_t timestamp) {
                assert(!received && payload == expected);
                assert(timestamp >= beforeSend - 999 && timestamp <= epochNs());
#ifdef __linux__
                assert(timestamp % 1000 == 0 && timestamp < beforePoll);
#else
                assert(timestamp >= beforePoll);
#endif
                received = true;
            });
        }
    };
    checkRead("\x81\x03one\x01\x02tw", "one");
    checkRead("\x80\x01o", "two");
}
