#pragma once

#include "core/Network.hpp"
#ifdef __linux__
#include "core/WsTimestamp.h"
#endif
#include <chrono>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>


class WsTimestampError : public std::runtime_error {
    public:
        using std::runtime_error::runtime_error;
};

class Ws {
    public:
        using MessageHandler = std::function<void(std::string_view, std::uint64_t)>;
        Ws(const std::string &url, const std::string &caFile, int connectTimeoutSeconds, std::string context = {});
        ~Ws();
        std::string diagnostics() const;
        Ws(const Ws &) = delete;
        Ws &operator=(const Ws &) = delete;
        bool poll(const MessageHandler &handler);
        void close();
        bool isOpen() const noexcept {
            return state == State::Open;
        }
        bool isClosed() const noexcept {
            return state == State::Closed;
        }
        std::uint64_t recvReturnNs() const noexcept {
#ifdef __linux__
            return receiveTimestamp.returnedNs;
#else
            return 0;
#endif
        }
        std::uint64_t plaintextReadyNs() const noexcept {
            return plaintextNs;
        }
        static void validateUpgrade(std::string_view response, std::string_view expectedAccept);

    private:
        friend void runWsParserBenchmark(const char *file);
        friend class WsTimestampTest;
        enum class State {
            Connecting,
            Handshake,
            Open,
            Closing,
            Closed
        };
        std::string connectionDetails() const;
        std::string transportFailure(std::string_view operation, CURLcode result) const;
        void sendFrame(std::uint8_t opcode, std::string_view payload);
        bool flushOutput();
        void parseFrames(const MessageHandler &handler, std::uint64_t ts);
        CURL *handle = nullptr;
        CURLM *multi = nullptr;
#ifdef __linux__
        WsTimestamp receiveTimestamp{};
        struct TlsEvents {
                bool enabled = false;
                int incoming = -1;
                int outgoing = -1;
                std::uint64_t incomingNs = 0;
                std::uint64_t outgoingNs = 0;
        } tlsEvents;
        void checkTimestamp() const;
#endif
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        std::uint64_t plaintextNs = 0;
        std::uint64_t lastPlaintextNs = 0;
        std::uint64_t lastMessageNs = 0;
        std::uint64_t lastPingNs = 0;
        std::uint64_t pongQueuedNs = 0;
        std::uint64_t pongSentNs = 0;
        std::size_t pongEnd = 0;
        int lastOpcode = -1;
        int peerCloseCode = -1;
        bool localCloseRequested = false;
        std::string established;
        State state = State::Connecting;
        std::string input;
        std::string output;
        std::size_t outputOffset = 0;
        std::string fragments;
        std::uint8_t fragmentedOpcode = 0;
        std::string request;
        std::string expectedAccept;
        char errorBuffer[CURL_ERROR_SIZE]{};
        std::string context;
        std::chrono::steady_clock::time_point deadline;
};
