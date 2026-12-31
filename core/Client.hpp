#pragma once

#include "core/Dpdk.hpp"
#include "core/SRB.hpp"
#include "enums/AssetParams.hpp"
#include <sys/types.h>


class Client {
    public:
        Client(const AssetParams &ap, bool cid, SRB &srb, const sCfg &cfg);
        ~Client();
        void run(Dpdk &network);
        ClientStatus status();
        ClientStatus close();

        bool putNowait(std::string_view msg, std::uint64_t ts) noexcept {
            return srb.putNowait(msg, ts);
        }

        bool isOpen() const {
            return channel.descriptor() >= 0 && channel.get().open.load(std::memory_order_acquire);
        }

        bool isReceiving() const {
            return receiving;
        }

        bool rotationRequested() const {
            return channel.descriptor() >= 0 && channel.get().shutdownNotice.load(std::memory_order_acquire);
        }

        static int worker(char **argv);
        const bool cid;

    private:
        friend class WsTimestampTest;
        friend class IngressFixture;
        void spawn();
        void collect(int flags);

        SRB &srb;
        const sCfg &cfg;
        std::string url;
        unsigned lane;
        unsigned slot;
        SharedMemory<PacketLink> channel;
        Dpdk *network{};
        pid_t pid{-1};
        ClientStatus result{};
        bool announced{};
        bool receiving{};
        bool overrunReported{};
};
