#pragma once

#include "core/Network.hpp"
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class WebSocket {
    public:
        using MessageHandler = std::function<void(std::string_view, std::uint64_t)>;
        WebSocket(
            const std::string &url,
            std::size_t maxMessageBytes,
            const std::string &caFile,
            int connectTimeoutSeconds
        );
        ~WebSocket();
        WebSocket(const WebSocket &) = delete;
        WebSocket &operator=(const WebSocket &) = delete;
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
        State state = State::Connecting;
        const std::size_t maxMessageBytes;
        std::string input;
        std::string output;
        std::size_t outputOffset = 0;
        std::string fragments;
        std::uint8_t fragmentedOpcode = 0;
        std::string request;
        std::string expectedAccept;
        std::chrono::steady_clock::time_point deadline;
};
