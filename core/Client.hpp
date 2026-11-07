#pragma once

#include "core/SRB.hpp"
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
        AssetParams ap;
        bool cid;

        Client(const AssetParams &ap, bool cid, SRB &srb, const RuntimeCfg &runTimeCfg);

        void run();

        void close();

        bool poll();

        bool putNowait(std::string_view msg, std::uint64_t ts) noexcept {
            return srb.putNowait(msg, ts, cid);
        }

        bool isOpen() const {
            return ws && ws->isOpen();
        }

    private:
        friend class ClientBenchmark;

        SRB &srb;
        RuntimeCfg runtime;
        std::unique_ptr<WebSocket> ws;
        std::string url;
};
