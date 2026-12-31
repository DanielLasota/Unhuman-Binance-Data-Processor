#pragma once

#include "core/PacketLink.hpp"
#include <openssl/ssl.h>
#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>


class Tcp;

class Ws {
    public:
        using MessageHandler = std::function<bool(std::string_view, std::uint64_t)>;
        Ws(Tcp &tcp, std::string_view url, const std::string &caFile, int connectTimeoutSeconds);
        Ws(const Ws &) = delete;
        Ws &operator=(const Ws &) = delete;
        bool poll(const MessageHandler &handler, bool pause = false);
        void close();
        bool isOpen() const noexcept {
            return state == State::Open;
        }
        bool isClosed() const noexcept {
            return state == State::Closed;
        }
        std::size_t pendingBytes() const noexcept {
            return pending;
        }
        ClientStatus status() const noexcept {
            return result;
        }
        static bool validateUpgrade(std::string_view response, std::string_view expectedAccept);
        std::function<void()> onOpen;
        std::function<void(int, std::string_view)> onClose;

    private:
        friend class Client;
        friend void runWsParserBenchmark(const char *file);
        friend class WsTimestampTest;
        enum class State {
            Connecting,
            Handshake,
            Open,
            Closing,
            Shutdown,
            Closed
        };
        using Clock = std::chrono::steady_clock;
        Ws() = default;
        bool fail(ClientStatus error);
        bool retry(int error);
        bool sendFrame(std::uint8_t opcode, std::string_view payload);
        bool handleClose(std::string_view payload);
        bool flushOutput();
        bool parseFrames(std::string_view bytes, const MessageHandler &handler, std::uint64_t ts);
        Tcp *tcp{};
        std::unique_ptr<SSL, decltype(&SSL_free)> tls{nullptr, SSL_free};
        State state = State::Connecting;
        ClientStatus result{};
        unsigned long tlsError{};
        int peerClose{-1};
        std::string input;
        std::string output;
        std::size_t outputOffset{};
        std::string fragments;
        std::uint8_t fragmentedOpcode{};
        std::string expectedAccept;
        Clock::time_point deadline;
        std::size_t pending{};
        std::uint64_t pongs{};
        bool deferred{};
        bool wantWrite{};
        std::uint64_t deferredNs{};
        std::array<char, 16384> plaintext;
};
