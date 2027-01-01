#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>


enum class ClientStatus : int {
    Ok,
    Disconnected,
    Timeout,
    Tls,
    Upgrade,
    Protocol,
    Timestamp,
    RingFull,
    PacketFull,
    TcpMemory,
    Configuration,
    Process,
    Device
};

struct alignas(64) Packet {
        std::uint64_t ns;
        std::uint16_t size;
        std::array<unsigned char, 1514> bytes;
};

template <std::size_t count> class PacketRing {
    public:
        static constexpr std::size_t capacity = count;
        static_assert((count & (count - 1)) == 0);
        static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

        template <std::size_t required = 1> Packet *reserve() noexcept {
            static_assert(required > 0 && required <= count);
            const auto pos = write.load(std::memory_order_relaxed);
            if (pos - cachedRead > count - required) {
                cachedRead = read.load(std::memory_order_acquire);
                if (pos - cachedRead > count - required)
                    return nullptr;
            }
            return &packets[pos & (count - 1)];
        }

        void publish() noexcept {
            write.store(write.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        }

        Packet *front() noexcept {
            const auto pos = read.load(std::memory_order_relaxed);
            if (pos == cachedWrite) {
                cachedWrite = write.load(std::memory_order_acquire);
                if (pos == cachedWrite)
                    return nullptr;
            }
            return &packets[pos & (count - 1)];
        }

        bool empty() const noexcept {
            return read.load(std::memory_order_acquire) == write.load(std::memory_order_acquire);
        }

        void pop() noexcept {
            read.store(read.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        }

    private:
        alignas(64) std::atomic<std::uint32_t> write{};
        std::uint32_t cachedRead{};
        alignas(64) std::atomic<std::uint32_t> read{};
        std::uint32_t cachedWrite{};
        std::array<Packet, count> packets;
};

struct PacketLink {
        std::array<unsigned char, 6> mac{};
        std::uint32_t address{};
        std::uint32_t gateway{};
        std::uint32_t netmask{};
        std::uint32_t peer{};
        std::uint16_t port{};
        bool immediateAck{};
        int cpu{-1};
        alignas(64) std::atomic<bool> stop{};
        std::atomic<ClientStatus> error{};
        std::atomic<bool> sharedCpu{};
        std::atomic<std::uint64_t> peerRx{};
        alignas(64) std::atomic<bool> open{};
        std::atomic<bool> received{};
        std::atomic<bool> shutdownNotice{};
        alignas(64) std::array<std::uint64_t, 4> rxQueues{};
        std::uint64_t rxBusySince{};
        std::atomic<std::uint64_t> rxMissed{};
        std::uint64_t txPackets{};
        std::uint64_t txBusy{};
        std::uint64_t txUnsent{};
        std::uint64_t busySince{};
        std::uint64_t acks{};
        std::uint32_t minAdvertised{65535};
        std::uint32_t zeroWindow{};
        bool blocked{};
        alignas(64) std::uint64_t messages{};
        std::uint64_t highWater{};
        std::size_t heldMax{};
        std::uint32_t minWindow{0xffffffff};
        std::uint32_t peakPbufs{};
        std::uint32_t peakBuffered{};
        std::uint32_t retransmissions{};
        std::uint32_t tcpDrops{};
        std::uint64_t maxTimerGapNs{};
        std::uint64_t timerChecks{};
        std::uint64_t pongs{};
        unsigned long tlsError{};
        int peerClose{-1};
        int tlsShutdown{};
        std::uint8_t receiveScale{};
        bool sack{};
        std::array<char, 16> protocol{};
        std::array<char, 64> cipher{};
        PacketRing<4096> rx;
        PacketRing<256> tx;
};

static_assert(std::atomic<ClientStatus>::is_always_lock_free && std::atomic<bool>::is_always_lock_free);
