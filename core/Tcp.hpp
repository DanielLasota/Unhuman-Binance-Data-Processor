#pragma once

#include "core/PacketLink.hpp"
#include <openssl/bio.h>
#include <lwip/tcp.h>
#include <chrono>
#include <memory>


class Tcp {
    public:
        explicit Tcp(PacketLink &link);
        ~Tcp();
        Tcp(const Tcp &) = delete;
        Tcp &operator=(const Tcp &) = delete;

        bool connect();
        BIO *makeBio();
        bool poll();
        void finish();

        bool ready() const noexcept {
            return established;
        }
        bool readable() const noexcept {
            return head != tail || buffered || eof;
        }
        std::uint64_t timestamp() const noexcept {
            return lastRead;
        }
        ClientStatus status() const noexcept {
            return result;
        }

    private:
        friend class WsTimestampTest;
        friend class IngressFixture;
        friend class RotationTest;
        void initialize();
        using Clock = std::chrono::steady_clock;
        struct Segment {
                pbuf *data;
                std::uint64_t ns;
        };
        struct Backlog {
                std::array<char, TCP_WND> bytes;
                std::array<std::uint64_t, TCP_WND> stamps;
        };

        static err_t transmit(netif *device, pbuf *data);
        static err_t receive(void *arg, tcp_pcb *pcb, pbuf *data, err_t error);
        static int read(BIO *bio, char *destination, int count);
        static int write(BIO *bio, const char *source, int count);
        void configure(tcp_pcb *connection);
        void serviceTimers();
        bool buffer(pbuf *data);
        int drain(char *destination, int count);

        PacketLink &link;
        netif device{};
        tcp_pcb *pcb{};
        bool established{};
        bool eof{};
        ClientStatus result{};
        std::uint64_t incoming{};
        std::uint64_t lastRead{};
        std::uint16_t offset{};
        std::uint32_t head{};
        std::uint32_t tail{};
        std::uint32_t start{};
        std::uint32_t buffered{};
        Clock::time_point lastCheck{};
        Clock::time_point ackDue{};
        std::array<Segment, PBUF_POOL_SIZE> segments{};
        std::unique_ptr<Backlog> backlog;
};
