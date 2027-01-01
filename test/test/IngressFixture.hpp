#pragma once

#include "core/Client.hpp"
#include "core/Network.hpp"
#include "core/Tcp.hpp"
#include "core/Ws.hpp"
#include "utils/Runtime.hpp"
#include <rte_eth_ring.h>
#include <rte_ethdev.h>
#include <rte_mbuf_dyn.h>
#include <rte_timer.h>
#include <lwip/stats.h>
#include <openssl/err.h>
#include <arpa/inet.h>
#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
#include <thread>


using namespace std::chrono_literals;

namespace {
using Clock = std::chrono::steady_clock;

void check(bool success, const char *message) {
    if (!success) {
        std::cerr << message << std::endl;
        ERR_print_errors_fp(stderr);
        std::abort();
    }
}

std::string frame(std::string_view payload) {
    std::string result(1, static_cast<char>(0x81));
    if (payload.size() < 126)
        result += static_cast<char>(payload.size());
    else {
        const int length = payload.size() <= 65535 ? 2 : 8;
        result += static_cast<char>(length == 2 ? 126 : 127);
        for (int i = length - 1; i >= 0; --i)
            result += static_cast<char>(payload.size() >> (8 * i));
    }
    result += payload;
    return result;
}
}

class IngressFixture {
    public:
        IngressFixture(int clientCpu = 1) {
            std::string cpu = "--lcores=0@" + std::to_string(sched_getcpu());
            std::array<std::string, 8>
                args{"test", cpu, "--no-huge", "--no-pci", "--no-shconf", "--no-telemetry", "-m", "96"};
            std::array<char *, 9> argv{};
            for (std::size_t i = 0; i < args.size(); ++i)
                argv[i] = args[i].data();
            check(rte_eal_init(args.size(), argv.data()) >= 0, "EAL init failed");
            check(rte_timer_subsystem_init() == 0, "timer init");
            for (unsigned i = 0; i < 4; ++i) {
                rx[i] = rte_ring_create(("rx" + std::to_string(i)).c_str(), 2048, 0, RING_F_SP_ENQ | RING_F_SC_DEQ);
                tx[i] = rte_ring_create(("tx" + std::to_string(i)).c_str(), 2048, 0, RING_F_SP_ENQ | RING_F_SC_DEQ);
                check(rx[i] && tx[i], "ring creation");
            }
            const int port = rte_eth_from_rings("offline", rx.data(), rx.size(), tx.data(), tx.size(), 0);
            check(port >= 0, "ring PMD");
            device.port = port;
            device.queues = 4;
            device.maintenanceTicks = rte_get_timer_hz() / 1000;
            device.pool = rte_pktmbuf_pool_create("pool", 8191, 128, 0, RTE_MBUF_DEFAULT_BUF_SIZE, 0);
            check(device.pool, "pool");
            rte_eth_conf config{};
            check(!rte_eth_dev_configure(port, 4, 4, &config), "eth configure");
            for (int i = 0; i < 4; ++i) {
                check(!rte_eth_rx_queue_setup(port, i, 1024, 0, nullptr, device.pool), "rx setup");
                check(!rte_eth_tx_queue_setup(port, i, 1024, 0, nullptr), "tx setup");
            }
            check(!rte_eth_dev_start(port), "port start");
            check(!rte_mbuf_dyn_rx_timestamp_register(&device.timestampOffset, &device.timestampFlag), "dynfield");
            device.address = inet_addr("10.0.0.2");
            device.gateway = inet_addr("10.0.0.1");
            device.netmask = inet_addr("255.255.255.0");
            device.mac = {2, 0, 0, 0, 0, 2};
            local->address = device.gateway;
            local->gateway = device.address;
            local->netmask = device.netmask;
            local->mac = {2, 0, 0, 0, 0, 1};
            local->immediateAck = true;
            server = std::make_unique<Tcp>(*local);
            server->initialize();
            auto *pcb = tcp_new();
            check(pcb && !tcp_bind(pcb, IP_ADDR_ANY, 443), "listen bind");
            listener = tcp_listen(pcb);
            check(listener, "listen");
            tcp_arg(listener, server.get());
            tcp_accept(listener, [](void *arg, tcp_pcb *connection, err_t error) -> err_t {
                auto &tcp = *static_cast<Tcp *>(arg);
                if (tcp.pcb || error != ERR_OK)
                    return ERR_MEM;
                tcp.configure(connection);
                tcp.established = true;
                return ERR_OK;
            });
            context.reset(SSL_CTX_new(TLS_server_method()));
            check(
                context && SSL_CTX_use_certificate_file(context.get(), wsCert, SSL_FILETYPE_PEM) &&
                    SSL_CTX_use_PrivateKey_file(context.get(), wsKey, SSL_FILETYPE_PEM),
                "certificate"
            );
            cfg.caFile = wsCert;
            cfg.cliCpus.fill(clientCpu);
            cfg.connTimeOutS = 5;
            cfg.cliIps.fill("10.0.0.1");
        }

        ~IngressFixture() {
            disconnect();
            tcp_close(listener);
            server.reset();
            rte_eth_dev_stop(device.port);
            rte_eth_dev_close(device.port);
            rte_mempool_free(device.pool);
            for (auto *ring : rx)
                rte_ring_free(ring);
            for (auto *ring : tx)
                rte_ring_free(ring);
            rte_eal_cleanup();
        }

        void connect(Market market, StreamType type, bool cid, bool wrongHost = false) {
            client = std::make_unique<Client>(AssetParams{market, type, {"btcusdt"}, {}}, cid, ring, cfg);
            if (wrongHost)
                client->url = "wss://wrong.example.invalid/stream";
            auto &link = client->channel.get();
            link.peer = device.gateway;
            link.immediateAck = cfg.immediateAck;
            link.cpu = cfg.cliCpus[client->lane];
            device.configure(link, client->slot);
            device.slots[client->slot].requested.store(&link);
            device.sync();
            client->spawn();
            check(client->pid > 0, "Client exec");
            tls.reset(SSL_new(context.get()));
            auto *bio = server->makeBio();
            check(tls && bio, "server BIO");
            SSL_set_bio(tls.get(), bio, bio);
            SSL_set_accept_state(tls.get());
            until([&] {
                return server->ready();
            });
        }

        void start(Market market, StreamType type, bool cid) {
            connect(market, type, cid);
            until([&] {
                return complete(SSL_accept(tls.get()));
            });
            const auto *name = SSL_get_servername(tls.get(), TLSEXT_NAMETYPE_host_name);
            check(
                name &&
                    std::string_view(name) == (market == Market::Spot ? "stream.binance.com" : "fstream.binance.com"),
                "SNI"
            );
            std::string request;
            until([&] {
                request += readTls();
                return request.contains("\r\n\r\n");
            });
            const std::string prefix = "Sec-WebSocket-Key: ";
            auto begin = request.find(prefix);
            check(begin != request.npos, "key missing");
            begin += prefix.size();
            const auto key = request.substr(begin, request.find("\r\n", begin) - begin);
            send(
                "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                websocketAccept(key) + "\r\n\r\n"
            );
            until([&] {
                return client->isOpen();
            });
            check(
                server->pcb && (server->pcb->flags & TF_WND_SCALE) && (server->pcb->flags & TF_SACK),
                "no TCP scaling or SACK"
            );
        }

        int clientPid() const {
            return client->pid;
        }

        const PacketLink &channel() const {
            return client->channel.get();
        }

        void receiveClose() {
            client->channel.get().stop.store(true, std::memory_order_release);
            std::string close;
            until([&] {
                close += readTls();
                return close.size() >= 8;
            });
            const auto *data = reinterpret_cast<const unsigned char *>(close.data());
            check(
                close.size() == 8 && data[0] == 0x88 && data[1] == 0x82 && (data[2] ^ data[6]) == 3 &&
                    (data[3] ^ data[7]) == 232,
                "masked normal Close"
            );
        }

        ClientStatus stopClient(bool inFlight = false) {
            receiveClose();
            if (inFlight)
                send(frame("in flight"));
            send(std::string_view("\x88\x02\x03\xe8", 4));
            until([&] {
                ERR_clear_error();
                const auto rc = SSL_shutdown(tls.get());
                return rc && complete(rc);
            });
            check(SSL_get_shutdown(tls.get()) == (SSL_SENT_SHUTDOWN | SSL_RECEIVED_SHUTDOWN), "TLS close_notify");
            const auto status = client->close();
            check(channel().peerClose == 1000 && channel().tlsShutdown == 3 && !channel().tlsError, "unclean shutdown");
            return status;
        }

        void disconnect(ClientStatus expected = ClientStatus::Ok) {
            if (!client)
                return;
            const auto status = expected == ClientStatus::Ok && clientPid() > 0 ? stopClient() : client->close();
            check(status == expected, "client stop");
            check(client->channel.get().timerChecks > 0, "timers");
            for (int i = 0; i < 5; ++i)
                pump();
            device.slots[client->slot].requested.store(nullptr);
            device.sync();
            tls.reset();
            server->finish();
            client.reset();
        }

    protected:
        bool complete(int rc) {
            if (rc == 1)
                return true;
            const auto error = SSL_get_error(tls.get(), rc);
            check(error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE, "TLS failed");
            return false;
        }

        void send(std::string_view bytes) {
            std::size_t count{};
            until([&] {
                return complete(SSL_write_ex(tls.get(), bytes.data(), bytes.size(), &count));
            });
            check(count == bytes.size(), "partial TLS write");
            pump();
        }

        std::string readTls() {
            char bytes[4096];
            std::size_t count{};
            if (complete(SSL_read_ex(tls.get(), bytes, sizeof(bytes), &count)))
                return {bytes, count};
            return {};
        }

        void expect(std::string_view payload, std::uint64_t expected) {
            std::string message;
            std::uint64_t stamp{};
            until([&] {
                return ring.getNowait(message, stamp);
            });
            if (message != payload || (expected && stamp != expected))
                std::cerr << message.size() << " bytes ts " << stamp << " expected " << expected << '\n';
            check(message == payload && stamp && (!expected || stamp == expected), "delivery mismatch");
        }

        void until(auto done) {
            const auto deadline = Clock::now() + 8s;
            while (!done()) {
                pump();
                if ((++iterations & 4095) == 0) {
                    const auto status = client ? client->status() : ClientStatus::Ok;
                    if (status != ClientStatus::Ok || Clock::now() >= deadline) {
                        std::cerr << "client " << static_cast<int>(status) << " stamp " << lastStamp << " filtered "
                                  << device.filtered << " server " << int(server->status()) << std::endl;
                        check(false, "timeout or client failure");
                    }
                }
            }
        }

        void enqueue(rte_mbuf *packet) {
            lastStamp = std::max(lastStamp + 1, epochNs());
            ++rxPackets;
            rxBytes += packet->pkt_len;
            packet->ol_flags |= device.timestampFlag;
            *RTE_MBUF_DYNFIELD(packet, device.timestampOffset, std::uint64_t *) = lastStamp;
            check(rte_ring_enqueue(rx[3], packet) == 0, "virtual RX full");
        }

        void pump() {
            while (auto *segment = local->tx.front()) {
                auto *packet = rte_pktmbuf_alloc(device.pool);
                check(packet, "virtual mbuf exhaustion");
                auto *data = rte_pktmbuf_append(packet, segment->size);
                check(data, "TX length");
                std::memcpy(data, segment->bytes.data(), segment->size);
                const bool payload = segment->size >= 54 && segment->bytes[23] == 6 &&
                    segment->size > 34u + (segment->bytes[46] >> 4) * 4u;
                local->tx.pop();
                if (payload && drop) {
                    drop = false;
                    std::memcpy(&lost, data + 38, 4);
                    rte_pktmbuf_free(packet);
                    continue;
                }
                const bool retransmission = payload && lost && std::memcmp(&lost, data + 38, 4) == 0;
                if (payload && reorder && !held) {
                    held = packet;
                    continue;
                }
                enqueue(packet);
                if (retransmission && !retransmissionNs)
                    retransmissionNs = lastStamp;
                if (held && payload) {
                    enqueue(held);
                    held = nullptr;
                    reorder = false;
                }
            }
            if (!device.poll()) {
                std::cerr << "invalid stamps=" << device.badStamp << " last=" << lastStamp
                          << " reference=" << device.clockNs << " filtered=" << device.filtered << std::endl;
                check(false, "PMD polling");
            }
            for (auto *queue : tx) {
                void *value;
                while (!rte_ring_dequeue(queue, &value)) {
                    auto *packet = static_cast<rte_mbuf *>(value);
                    auto *segment = local->rx.reserve();
                    check(segment, "server RX full");
                    segment->ns = epochNs();
                    segment->size = packet->pkt_len;
                    std::memcpy(segment->bytes.data(), rte_pktmbuf_mtod(packet, char *), segment->size);
                    if (segment->size >= 54 && segment->bytes[23] == 6) {
                        const auto *tcp = segment->bytes.data() + 34;
                        const auto window = (tcp[14] << 8) | tcp[15];
                        if (tcp[13] & 0x10) {
                            ++ackPackets;
                            minimumWindow = std::min(minimumWindow, static_cast<unsigned>(window));
                            if (!window)
                                sawZero = true;
                            else if (sawZero)
                                reopened = true;
                        }
                    }
                    local->rx.publish();
                    rte_pktmbuf_free(packet);
                }
            }
            server->poll();
        }

        Dpdk device;
        std::array<rte_ring *, 4> rx{}, tx{};
        std::unique_ptr<PacketLink> local = std::make_unique<PacketLink>();
        std::unique_ptr<Tcp> server;
        tcp_pcb *listener{};
        std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context{nullptr, SSL_CTX_free};
        std::unique_ptr<SSL, decltype(&SSL_free)> tls{nullptr, SSL_free};
        sCfg cfg;
        SRB ring;
        std::unique_ptr<Client> client;
        std::uint64_t rxPackets{}, rxBytes{}, ackPackets{};
        unsigned minimumWindow{65535};
        std::uint64_t lastStamp{};
        unsigned iterations{};
        bool drop{}, reorder{}, sawZero{}, reopened{};
        std::uint64_t retransmissionNs{};
        std::uint32_t lost{};
        rte_mbuf *held{};
};
