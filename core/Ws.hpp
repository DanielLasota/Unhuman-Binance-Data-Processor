#pragma once

#include "core/Network.hpp"
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>


class Ws {
    public:
        using MessageHandler = std::function<void(std::string_view, std::uint64_t)>;
        Ws(const std::string &url, const std::string &caFile, int connectTimeoutSeconds);
        ~Ws();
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
        static void validateUpgrade(std::string_view response, std::string_view expectedAccept);

    private:
        friend void runWsParserBenchmark(const char *file);
        enum class State {
            Connecting,
            Handshake,
            Open,
            Closing,
            Closed
        };
        void sendFrame(std::uint8_t opcode, std::string_view payload);
        bool flushOutput();
        void parseFrames(const MessageHandler &handler, std::uint64_t ts);
        CURL *handle = nullptr;
        CURLM *multi = nullptr;
#ifdef __linux__
        std::uint64_t receiveTimestampNs = 0;
#endif
        State state = State::Connecting;
        std::string input;
        std::string output;
        std::size_t outputOffset = 0;
        std::string fragments;
        std::uint8_t fragmentedOpcode = 0;
        std::string request;
        std::string expectedAccept;
        std::chrono::steady_clock::time_point deadline;
};
