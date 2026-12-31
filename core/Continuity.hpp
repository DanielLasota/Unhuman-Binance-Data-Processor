#pragma once

#include "enums/Market.hpp"
#include <atomic>
#include <cstdint>
#include <optional>


class Continuity {
    public:
        enum class Result {
            Continuous,
            Gap,
            Stale,
            Recovered
        };

        bool trade(std::uint64_t id) {
            const bool gap = lastTrade && (id <= *lastTrade || id - *lastTrade != 1);
            lastTrade = id;
            return !gap;
        }

        Result depth(Market market, std::uint64_t first, std::uint64_t last, std::uint64_t previous, bool snapshots) {
            const bool spot = market == Market::Spot;
            const auto before = lastDepth;
            lastDepth = last;
            if (before && (last <= *before || (spot ? first > *before + 1 : previous != *before))) {
                if (snapshots)
                    phase.store(Phase::Requested, std::memory_order_release);
                return Result::Gap;
            }
            if (phase.load(std::memory_order_acquire) != Phase::Saved || (spot ? last <= snapshot : last < snapshot))
                return Result::Continuous;
            if (first > snapshot + static_cast<unsigned>(spot)) {
                phase.store(Phase::Requested, std::memory_order_release);
                return Result::Stale;
            }
            phase.store(Phase::Idle, std::memory_order_release);
            return Result::Recovered;
        }

        bool beginSnapshot() {
            auto expected = Phase::Requested;
            return phase.compare_exchange_strong(expected, Phase::Fetching, std::memory_order_acq_rel);
        }

        void requestSnapshot() {
            auto expected = Phase::Idle;
            phase.compare_exchange_strong(expected, Phase::Requested, std::memory_order_acq_rel);
        }

        void finishSnapshot(std::optional<std::uint64_t> id) {
            auto expected = Phase::Fetching;
            if (id)
                snapshot = *id;
            phase.compare_exchange_strong(expected, id ? Phase::Saved : Phase::Requested, std::memory_order_release);
        }

        std::optional<std::uint64_t> lastTrade;
        std::optional<std::uint64_t> lastDepth;

    private:
        enum class Phase {
            Idle,
            Requested,
            Fetching,
            Saved
        };
        std::atomic<Phase> phase{};
        std::uint64_t snapshot{};
};
