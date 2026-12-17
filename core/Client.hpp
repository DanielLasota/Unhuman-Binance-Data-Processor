#pragma once

#include "core/LatencyWindow.hpp"
#include "core/SRB.hpp"
#include "core/Ws.hpp"
#include "enums/AssetParams.hpp"
#include "enums/sCfg.hpp"
#include "utils/Runtime.hpp"
#include <memory>
#include <thread>


class BufferOverrun : public std::runtime_error {
    public:
        using std::runtime_error::runtime_error;
};

class Client {
    public:
        AssetParams ap;
        bool cid;

        Client(const AssetParams &ap, bool cid, SRB &srb, const sCfg &sCfg);

        void run(bool reconnect = false);

        std::string connectionContext() const;

        void close();

        void rethrowIfFailed() const {
            if (failure.failed())
                failure.rethrow();
        }

        bool putNowait(std::string_view msg, std::uint64_t ts) noexcept {
            return srb.putNowait(msg, ts);
        }

        bool isOpen() const {
            return open.load(std::memory_order_acquire);
        }

    private:
        friend class ClientBenchmark;

        bool poll();
        void reportFailure(const char *reason) const noexcept;

        void flushLatency() noexcept;
        FlightRecorder::LatencyWindow latency;
        const std::size_t lane;
        SRB &srb;
        sCfg sCfg;
        std::unique_ptr<Ws> ws;
        std::string url;
        std::atomic<bool> open{false};
        FailureState failure;
        std::jthread thread;
};
