#pragma once

#include "core/FlightRecorder.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <string_view>


namespace FlightRecorder {
constexpr std::uint64_t windowNs = 10'000'000;

template <std::size_t size> inline void sendSample(std::array<std::uint64_t, size> packet) noexcept {
#ifdef __linux__
    packet.back() = lost.load(std::memory_order_relaxed);
    const auto bytes = packet.size() * sizeof(packet.front());
    if (send(channel, packet.data(), bytes, MSG_DONTWAIT | MSG_NOSIGNAL) != static_cast<ssize_t>(bytes))
        lost.fetch_add(1, std::memory_order_relaxed);
#else
    static_cast<void>(packet);
#endif
}

struct LatencyWindow {
        std::uint64_t kernelNs = 0;
        std::uint64_t returnedNs = 0;
        std::uint64_t plaintextNs = 0;
        std::uint64_t frameNs = 0;
        std::uint64_t position = 0;
        std::uint64_t messages = 0;
        std::uint64_t bytes = 0;
        std::uint64_t events = 0;
        std::uint64_t transactions = 0;
        std::int64_t minLagNs = 0;
        std::int64_t maxLagNs = 0;
        std::int64_t maxExchangeNs = 0;
        std::uint64_t peakKernelNs = 0;
        std::uint64_t peakReturnedNs = 0;
        std::uint64_t peakPlaintextNs = 0;
        std::uint64_t elevated = 0;

        static std::int64_t timestamp(std::string_view prefix, char key, bool spot) noexcept {
            auto offset = prefix.find(key);
            while (offset != std::string_view::npos &&
                   (!offset || prefix[offset - 1] != '"' || !prefix.substr(offset + 1).starts_with("\":")))
                offset = prefix.find(key, offset + 1);
            if (offset == std::string_view::npos)
                return 0;
            const auto value = prefix.substr(offset + 3);
            const std::size_t digits = spot ? 16 : 13;
            if (value.size() <= digits || (value[digits] != ',' && value[digits] != '}'))
                return 0;
            std::int64_t result = 0;
            const auto end = value.data() + digits;
            const auto parsed = std::from_chars(value.data(), end, result);
            if (parsed.ec != std::errc{} || parsed.ptr != end || result <= 0 ||
                result > INT64_MAX / (spot ? 1000 : 1000000))
                return 0;
            return result * (spot ? 1000 : 1000000);
        }

        static int level(std::int64_t lagNs) noexcept {
            return lagNs >= 100'000'000 ? 3 : lagNs >= 50'000'000 ? 2 : lagNs >= 25'000'000 ? 1 : 0;
        }

        bool observe(
            std::string_view msg,
            bool spot,
            std::uint64_t ns,
            std::uint64_t returned,
            std::uint64_t plaintext
        ) noexcept {
            ++messages;
            bytes += msg.size();
            const auto prefix = msg.substr(0, 384);
            const auto event = timestamp(prefix, 'E', spot);
            if (!event || ns > INT64_MAX)
                return false;
            const auto lag = static_cast<std::int64_t>(ns) - event;
            elevated += lag >= 10'000'000;
            const auto previous = level(maxLagNs);
            if (!events || lag < minLagNs)
                minLagNs = lag;
            if (!events || lag > maxLagNs) {
                maxLagNs = lag;
                peakKernelNs = ns;
                peakReturnedNs = returned;
                peakPlaintextNs = plaintext;
            }
            ++events;
            if (const auto transaction = timestamp(prefix, 'T', spot)) {
                if (!transactions || event - transaction > maxExchangeNs)
                    maxExchangeNs = event - transaction;
                ++transactions;
            }
            return level(maxLagNs) > previous;
        }

        std::array<std::uint64_t, 19> packet(std::uint64_t lane, bool peak) const noexcept {
            return {
                static_cast<std::uint64_t>(peak ? 'P' : 'L'),
                lane,
                kernelNs,
                returnedNs,
                plaintextNs,
                frameNs,
                position,
                messages,
                bytes,
                events,
                transactions,
                static_cast<std::uint64_t>(minLagNs),
                static_cast<std::uint64_t>(maxLagNs),
                static_cast<std::uint64_t>(maxExchangeNs),
                peakKernelNs,
                peakReturnedNs,
                peakPlaintextNs,
                elevated,
                0
            };
        }
};
}
