#pragma once

#include "core/PacketLink.hpp"
#include "enums/sCfg.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>


struct rte_mbuf;
struct rte_mempool;

class Dpdk {
    public:
        ~Dpdk();
        bool start(const sCfg &cfg);
        void configure(PacketLink &link, unsigned slot);
        void attach(unsigned slot, PacketLink *link);
        bool poll();
        void quiesce();

    private:
        friend class WsTimestampTest;
        friend class IngressFixture;
        friend class RotationTest;
        struct alignas(64) Slot {
                std::atomic<PacketLink *> requested{};
                std::atomic<PacketLink *> active{};
        };
        void sync();
        void receive(rte_mbuf *packet, unsigned queue);
        bool transmit(PacketLink &link, unsigned queue);
        bool readRss(std::uint16_t retaSize, std::uint16_t keySize);
        void report();

        std::array<Slot, 8> slots{};
        std::array<PacketLink *, 8> links{};
        std::array<unsigned, 8> nextPort{};
        std::array<unsigned char, 6> mac{};
        std::uint32_t address{};
        std::uint32_t gateway{};
        std::uint32_t netmask{};
        std::uint16_t port{};
        std::uint16_t queues{1};
        int timestampOffset{-1};
        std::uint64_t timestampFlag{};
        rte_mempool *pool{};
        std::vector<std::uint16_t> reta;
        alignas(4) std::array<std::uint32_t, 16> rssKey{};
        std::atomic<bool> reset{};
        bool initialized{};
        bool started{};
        std::uint64_t nextMaintenance{};
        std::uint64_t maintenanceTicks{};
        std::uint64_t maxGapTicks{};
        std::uint64_t nextPoolCheck{};
        std::uint64_t cleaned{};
        unsigned minMbufs{~0u};
        std::uint64_t filtered{};
        std::uint64_t badStamp{};
        std::uint64_t firstStamp{};
        std::uint64_t clockNs{};
        std::uint64_t arp{};
        std::uint64_t tcpRx{};
        std::uint64_t ipVerified{};
        std::uint64_t tcpVerified{};
        std::uint64_t rssPackets{};
        std::uint64_t synTx{};
        std::uint64_t rxBase{};
        std::uint64_t txBase{};
        std::array<std::uint64_t, 4> sent{};
};
