#pragma once

#include "core/SharedRingBuffer.hpp"
#include "core/WebSocket.hpp"
#include "enums/AssetParams.hpp"
#include "enums/RuntimeCfg.hpp"
#include <memory>

class BufferOverrun : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Client {
public:
    Client(
        const AssetParams &ap,
        bool cid,
        SharedRingBuffer &clientToCollectorSrb,
        const RuntimeCfg &runtime
    );
    void run();
    void close();
    bool poll();
    bool putNowait(
        std::string_view msg,
        std::uint64_t ts
    ) noexcept {
        return clientToCollectorSrb.putNowait(msg, ts, cid);
    }
    bool isOpen() const {
        return ws && ws->isOpen();
    }
    void updateSubscription(
        const std::string &action,
        const std::string &pair
    );
    AssetParams ap;
    bool cid;

private:
    SharedRingBuffer &clientToCollectorSrb;
    RuntimeCfg runtime;
    std::unique_ptr<WebSocket> ws;
    std::string url;
};
