#pragma once

#include "core/SRB.hpp"
#include "core/WebSocket.hpp"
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

        void run();

        void close();

        void rethrowIfFailed() const {
            if (failure.failed())
                failure.rethrow();
        }

        bool putNowait(std::string_view msg, std::uint64_t ts) noexcept {
            return srb.putNowait(msg, ts, cid);
        }

        bool isOpen() const {
            return open.load(std::memory_order_acquire);
        }

    private:
        friend class ClientBenchmark;

        bool poll();

        SRB &srb;
        sCfg sCfg;
        std::unique_ptr<WebSocket> ws;
        std::string url;
        std::atomic<bool> open{false};
        FailureState failure;
        std::jthread thread;
};
