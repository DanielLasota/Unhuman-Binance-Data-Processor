#include "test/test/IngressFixture.hpp"
#include <sys/socket.h>
#include <sys/wait.h>
#include <filesystem>
#include <vector>


class WsTimestampTest : public IngressFixture {
    public:
        void exhaustion() {
            auto link = std::make_unique<PacketLink>();
            device.configure(*link, 0);
            device.slots[0].requested.store(link.get());
            device.sync();
            auto *frame = link->tx.reserve();
            check(frame, "TX reservation");
            frame->size = 42;
            frame->bytes[12] = 8;
            frame->bytes[13] = 6;
            std::memcpy(frame->bytes.data() + 28, &device.address, 4);
            std::memcpy(frame->bytes.data() + 38, &device.gateway, 4);
            link->tx.publish();
            std::vector<rte_mbuf *> buffers;
            while (auto *packet = rte_pktmbuf_alloc(device.pool))
                buffers.push_back(packet);
            check(!buffers.empty() && !device.transmit(*link, 0), "mbuf exhaustion went undetected");
            check(link->tx.front() == frame && !link->txPackets, "TX lost on mbuf exhaustion");
            for (auto *packet : buffers)
                rte_pktmbuf_free(packet);
            for (unsigned i = 0; i < rte_ring_get_capacity(tx[0]); ++i)
                check(!rte_ring_enqueue(tx[0], this), "TX fill");
            check(device.transmit(*link, 0) && link->txBusy == 1 && link->tx.front() == frame, "TX retry");
            link->busySince = rte_get_timer_cycles() - rte_get_timer_hz();
            check(!device.transmit(*link, 0) && link->txBusy == 2, "stalled TX did not fail");
            void *value{};
            while (!rte_ring_dequeue(tx[0], &value))
                check(value == this, "unexpected TX");
            check(device.transmit(*link, 0) && !link->tx.front() && link->txPackets == 1, "TX did not recover");
            check(!rte_ring_dequeue(tx[0], &value), "expected one TX packet");
            auto *reply = static_cast<rte_mbuf *>(value);
            auto *data = rte_pktmbuf_mtod(reply, unsigned char *);
            std::memcpy(data + 28, &device.gateway, 4);
            std::memcpy(data + 38, &device.address, 4);
            for (unsigned i = 0; i < link->rx.capacity; ++i) {
                auto *packet = link->rx.reserve();
                check(packet, "RX fill");
                packet->ns = i + 1;
                link->rx.publish();
            }
            enqueue(reply);
            check(device.poll() && link->rxMissed == 1 && link->rxBusySince, "RX overflow went undetected");
            link->rxBusySince = rte_get_timer_cycles() - rte_get_timer_hz();
            device.nextMaintenance = 0;
            check(!device.poll() && link->error == ClientStatus::PacketFull, "stalled RX did not fail");
            check(device.minMbufs == 8190, "mbuf sampling");
            for (unsigned i = 0; i < link->rx.capacity; ++i) {
                check(link->rx.front() && link->rx.front()->ns == i + 1, "RX overwrite");
                link->rx.pop();
            }
            check(!link->rx.front(), "spurious delivery");
            for (unsigned i = 0; i < link->tx.capacity; ++i) {
                check(link->tx.reserve(), "TX fill");
                link->tx.publish();
            }
            Tcp writer(*link);
            netif nic{};
            nic.state = &writer;
            pbuf payload{};
            check(
                Tcp::transmit(&nic, &payload) == ERR_MEM && writer.status() == ClientStatus::PacketFull,
                "client TX overflow went undetected"
            );
            device.slots[0].requested.store(nullptr);
            device.sync();
            device.nextMaintenance = 0;
            device.reset.store(true);
            check(!device.poll(), "reset did not stop PMD");
            check(rte_mempool_avail_count(device.pool) == 8191, "mbuf leak");
        }

        void reset() {
            const std::string full(SRB::capacity - SRB::metaSize, 'x');
            check(ring.putNowait(full, 1), "initial pressure");
            start(Market::Spot, StreamType::TradeStream, false);
            send(frame("first") + frame("second") + "\x89\x01X");
            const auto ns = lastStamp;
            std::string pong;
            until([&] {
                pong += readTls();
                return pong.size() == 7;
            });
            device.nextMaintenance = 0;
            device.reset.store(true);
            check(!device.poll(), "missed reset");
            device.quiesce();
            check(client->status() == ClientStatus::Device, "PMD failure notification");
            std::string payload;
            std::uint64_t stamp{};
            check(ring.getNowait(payload, stamp) && payload == full && stamp == 1, "overwritten SRB");
            const auto startTime = Clock::now();
            check(client->close() == ClientStatus::Device && Clock::now() - startTime < 1s, "dead device Close");
            device.quiesce();
            check(channel().txUnsent && channel().tx.empty(), "undeliverable TX accounting");
            check(channel().messages == 2 && channel().heldMax > 0, "lost buffered records on reset");
            expect("first", ns);
            expect("second", ns);
            check(ring.empty(), "duplicate on reset");
            device.reset.store(false);
            disconnect(ClientStatus::Device);
        }

        void pauseClient() {
            int status{};
            check(
                !kill(clientPid(), SIGSTOP) && waitpid(clientPid(), &status, WUNTRACED) == clientPid() &&
                    WIFSTOPPED(status),
                "pause client before batch"
            );
        }

        void packetPressure(std::string_view mode) {
            const bool freezeRx = mode != "tx";
            const bool overrun = mode == "overrun" || mode == "stuck";
            start(Market::Spot, StreamType::TradeStream, false);
            until([&] {
                return local->tx.empty();
            });
            const auto message = frame("before");
            std::size_t sent{};
            check(
                SSL_write_ex(tls.get(), message.data(), message.size(), &sent) && sent == message.size(),
                "test segment"
            );
            check(local->tx.front() && local->tx.front()->size > 54, "no segment to duplicate");
            const auto segment = *local->tx.front();
            pump();
            expect("before", lastStamp);
            until([&] {
                return channel().tx.empty() && channel().rx.empty() && !server->pcb->unacked;
            });
            if (freezeRx)
                pauseClient();
            else
                for (unsigned i = 0; i < rte_ring_get_capacity(tx[0]); ++i)
                    check(!rte_ring_enqueue(tx[0], this), "TX fill");
            const auto copies = freezeRx ? 4095u : 768u;
            const auto acks = channel().acks;
            for (unsigned i = 0; i < copies; ++i) {
                auto *packet = rte_pktmbuf_alloc(device.pool);
                check(packet, "duplicate mbuf");
                auto *data = rte_pktmbuf_append(packet, segment.size);
                check(data, "duplicate size");
                std::memcpy(data, segment.bytes.data(), segment.size);
                enqueue(packet);
                if (rte_ring_count(rx[3]) == 16)
                    check(device.poll(), "PMD stopped during pressure");
            }
            while (rte_ring_count(rx[3]))
                check(device.poll(), "PMD stopped during pressure");
            if (!freezeRx) {
                std::this_thread::sleep_for(20ms);
                check(device.poll() && channel().txBusy, "TX did not stall");
                void *token{};
                while (!rte_ring_dequeue(tx[0], &token))
                    check(token == this, "TX queue overwrite");
                check(client->status() == ClientStatus::Ok, "client exited during transient TX stall");
            }
            send(frame("after") + "\x89\x01X");
            const auto stamp = lastStamp;
            if (overrun) {
                const auto bytes = frame("recovered");
                check(
                    SSL_write_ex(tls.get(), bytes.data(), bytes.size(), &sent) && sent == bytes.size(),
                    "overrun TLS write"
                );
                auto *lostPacket = local->tx.front();
                check(lostPacket && lostPacket->size > 54, "missing overflow segment");
                std::uint32_t sequence;
                std::memcpy(&sequence, lostPacket->bytes.data() + 38, 4);
                pump();
                lost = sequence;
            }
            if (mode == "stuck") {
                const auto deadline = Clock::now() + 2s;
                while (device.poll())
                    check(Clock::now() < deadline, "persistent overrun not detected");
                check(channel().rxMissed == 1 && client->status() == ClientStatus::PacketFull, "wrong RX failure");
                device.quiesce();
                client->channel.get().stop.store(true, std::memory_order_release);
                check(!kill(clientPid(), SIGCONT), "resume after RX timeout");
                while (clientPid() > 0 && Clock::now() < deadline) {
                    device.quiesce();
                    client->status();
                }
                check(clientPid() < 0 && channel().messages == 2, "failed to drain before restart");
                expect("after", stamp);
                check(ring.empty(), "accepted dropped packet");
                disconnect(ClientStatus::PacketFull);
                return;
            }
            if (freezeRx) {
                check(!kill(clientPid(), SIGCONT), "resume after RX pressure");
                check(client->status() == ClientStatus::Ok, "client failed to buffer one RX ring");
            }
            std::string pong;
            until([&] {
                pong += readTls();
                return pong.size() == 7;
            });
            expect("after", stamp);
            check(channel().acks - acks >= copies && ring.empty(), "lost ACK or duplicate message");
            if (overrun) {
                send(frame("following"));
                const auto earlier = lastStamp;
                until([&] {
                    return retransmissionNs;
                });
                const auto recovered = retransmissionNs;
                check(recovered > earlier, "no retransmission after pressure");
                expect("recovered", recovered);
                expect("following", recovered);
                check(ring.empty() && channel().rxMissed == 1 && !channel().rxBusySince, "RX recovery accounting");
            }
            disconnect();
        }

        void peerReset() {
            start(Market::Spot, StreamType::TradeStream, false);
            pauseClient();
            std::string batch;
            for (int i = 0; i < 150; ++i)
                batch += frame(std::to_string(i));
            send(batch + "\x89\x01X");
            const auto first = lastStamp;
            send(frame("complete") + std::string("\x81\x09partial", 9));
            const auto second = lastStamp;
            tcp_abort(server->pcb);
            pump();
            check(lastStamp > second && second > first && !kill(clientPid(), SIGCONT), "resume after RST");
            const auto end = Clock::now() + 4s;
            while (client->status() == ClientStatus::Ok && Clock::now() < end)
                pump();
            check(client->status() == ClientStatus::Disconnected, "RST must still cause reconnect");
            check(channel().messages == 151, "lost authenticated records preceding RST");
            for (int i = 0; i < 150; ++i)
                expect(std::to_string(i), first);
            expect("complete", second);
            check(ring.empty(), "accepted partial frame or duplicate after RST");
            disconnect(ClientStatus::Disconnected);
        }

        void controlBurst() {
            start(Market::Spot, StreamType::TradeStream, false);
            const std::string message(161, 'b');
            const auto data = frame(message);
            std::string batch;
            for (int i = 0; i < 96; ++i)
                batch += data;
            batch += "\x89\x01X";
            constexpr unsigned bursts = 1024;
            constexpr unsigned messages = bursts * 96;
            unsigned sent{}, consumed{}, pongs{};
            const auto initialAcks = ackPackets;
            std::string responses, payload;
            std::uint64_t previous{}, stamp{};
            until([&] {
                if (sent < bursts && sent * 96 - consumed < 2048) {
                    std::size_t count{};
                    if (complete(SSL_write_ex(tls.get(), batch.data(), batch.size(), &count))) {
                        check(count == batch.size(), "short burst write");
                        ++sent;
                    }
                }
                for (int i = 0; i < 64 && ring.getNowait(payload, stamp); ++i) {
                    check(payload == message && stamp >= previous && stamp, "invalid burst payload");
                    previous = stamp;
                    ++consumed;
                }
                responses += readTls();
                while (responses.size() >= 7) {
                    const auto *data = reinterpret_cast<const unsigned char *>(responses.data());
                    check(data[0] == 0x8a && data[1] == 0x81 && (data[2] ^ data[6]) == 'X', "invalid busy Pong");
                    responses.erase(0, 7);
                    ++pongs;
                }
                check(pongs <= sent && consumed <= messages, "duplicate burst");
                return consumed == messages && pongs == bursts;
            });
            check(responses.empty() && ring.empty() && ackPackets - initialAcks > bursts, "control starvation");
            check(stopClient() == ClientStatus::Ok && channel().timerChecks > 5, "no periodic timers");
            check(
                channel().pongs == bursts && channel().peakPbufs && channel().sack &&
                    channel().receiveScale == TCP_RCV_SCALE && channel().acks >= bursts,
                "incomplete TCP metrics"
            );
            std::cout << "Validated " << consumed << " payloads and " << pongs << " Pongs, ACK packets "
                      << ackPackets - initialAcks << ", timer calls " << channel().timerChecks << '\n';
            disconnect();
        }

        void rejectCertificate(bool wrongHost) {
            if (!wrongHost)
                cfg.caFile.clear();
            connect(Market::Spot, StreamType::TradeStream, false, wrongHost);
            const auto deadline = Clock::now() + 5s;
            bool alert{};
            while (client->status() == ClientStatus::Ok && Clock::now() < deadline) {
                pump();
                if (!alert && server->readable()) {
                    ERR_clear_error();
                    const int rc = SSL_accept(tls.get());
                    check(rc != 1 && !client->isOpen(), "accepted invalid TLS peer");
                    alert = SSL_get_error(tls.get(), rc) == SSL_ERROR_SSL;
                }
            }
            check(ring.empty(), "untrusted payload published");
            disconnect(ClientStatus::Tls);
        }

        void requirePong() {
            send("\x89\x01p");
            std::string pong;
            const auto deadline = Clock::now() + 1s;
            while (pong.size() < 7 && Clock::now() < deadline) {
                pump();
                pong += readTls();
            }
            check(
                pong.size() == 7 && static_cast<unsigned char>(pong[0]) == 0x8a &&
                    static_cast<unsigned char>(pong[1]) == 0x81 && (pong[2] ^ pong[6]) == 'p',
                "Pong starved behind SRB watermark"
            );
        }

        void partialDrain() {
            const auto payload = [](unsigned id) {
                return std::string(SRB::capacity / 4 - SRB::metaSize, static_cast<char>('a' + id));
            };
            std::array<std::uint64_t, 20> stamps{};
            for (unsigned i = 0; i < 4; ++i) {
                stamps[i] = i + 1;
                check(ring.putNowait(payload(i), stamps[i]), "SRB padding");
            }
            start(Market::Spot, StreamType::TradeStream, false);
            unsigned consumed = 0;
            for (unsigned i = 4; i < stamps.size(); ++i) {
                if (i >= 8) {
                    expect(payload(consumed), stamps[consumed]);
                    ++consumed;
                    until([&] {
                        return ring.usedByProducer() == SRB::capacity;
                    });
                }
                send(frame(payload(i)));
                until([&] {
                    return server->pcb && !server->pcb->unacked && !server->pcb->unsent;
                });
                stamps[i] = lastStamp;
                if (i >= 7)
                    requirePong();
            }
            for (; consumed < stamps.size(); ++consumed)
                expect(payload(consumed), stamps[consumed]);
            check(stopClient() == ClientStatus::Ok, "partial-drain close");
            check(
                channel().messages == 16 && channel().heldMax == SRB::capacity && channel().pongs == 13 && ring.empty(),
                "partial-drain accounting"
            );
            disconnect();
        }

        void pingDuringPressure() {
            const std::string padding(950000, 'q');
            check(ring.putNowait(padding, 1), "SRB padding");
            start(Market::Spot, StreamType::TradeStream, false);
            send(frame("before"));
            const auto before = lastStamp;
            send(frame(R"({ "stream" : "!serverShutdown", "data":{"e":"serverShutdown"} })"));
            send(frame("between"));
            const auto between = lastStamp;
            requirePong();
            check(client->rotationRequested(), "missed shutdown notice during pressure");
            send(frame("held"));
            const auto stamp = lastStamp;
            expect(padding, 1);
            expect("before", before);
            expect("between", between);
            expect("held", stamp);
            disconnect();
            check(ring.empty(), "duplicate after pressure");
        }

        static void parser() {
            const std::string header = "HTTP/1.1 101 OK\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\n"
                                       "Sec-WebSocket-Accept: abc\r\n";
            assert(Ws::validateUpgrade(header + "\r\n", "abc"));
            assert(!Ws::validateUpgrade(header + "\r\n", "xyz"));
            assert(!Ws::validateUpgrade(header + "Upgrade: websocket\r\n\r\n", "abc"));
            assert(!Ws::validateUpgrade(header + "Sec-WebSocket-Extensions: x\r\n\r\n", "abc"));
            using namespace std::string_view_literals;
            const Ws::MessageHandler unexpected = [](auto, auto) {
                std::abort();
                return false;
            };
            for (const auto bytes :
                 {"\x81\x80"sv,
                  "\xc1\x00"sv,
                  "\x09\x00"sv,
                  "\x88\x01z"sv,
                  "\x80\x00"sv,
                  "\x83\x00"sv,
                  "\x8b\x00"sv,
                  "\x81\x7e\x00\x01x"sv,
                  "\x81\x7f\x80\0\0\0\0\0\0\0"sv,
                  "\x89\x7e"sv,
                  "\x01\x00\x82\x00"sv,
                  "\x88\x02\x03\xed"sv}) {
                Ws ws;
                assert(!ws.parseFrames(bytes, unexpected, 1) && ws.status() == ClientStatus::Protocol);
            }
            Ws close;
            assert(close.parseFrames("\x88\x03\x03\xe8\xff"sv, unexpected, 1));
            for (std::size_t length : {0, 1, 125, 126, 65535, 65536, 1048564}) {
                Ws ws;
                const std::string payload(length, '\xff');
                auto bytes = frame(payload);
                unsigned messages{};
                for (std::size_t i = 0; i < bytes.size(); i += 1031)
                    assert(ws.parseFrames(
                        std::string_view(bytes).substr(i, 1031),
                        [&](auto text, auto ns) {
                            ++messages;
                            return text == payload && ns == i + 1;
                        },
                        i + 1
                    ));
                assert(messages == 1 && ws.input.empty());
            }
            Ws blocked;
            const auto blockedFrame = "\x01\x02he\x80\x03llo\x81\x02ok"sv;
            assert(blocked.parseFrames(
                blockedFrame,
                [](auto, auto) {
                    return false;
                },
                123
            ));
            assert(blocked.pendingBytes() == 5 + SRB::metaSize && blocked.deferred);
            unsigned resumed{};
            assert(blocked.parseFrames(
                {},
                [&](auto text, auto ns) {
                    return ns == 123 && text == (resumed++ ? "ok" : "hello");
                },
                blocked.deferredNs
            ));
            assert(resumed == 2 && !blocked.pendingBytes() && !blocked.deferred && blocked.fragments.empty());
            Ws overflow;
            assert(!overflow.parseFrames(frame(std::string(SRB::capacity, 'x')), unexpected, 1));
            assert(overflow.status() == ClientStatus::RingFull);
        }

        void smallSegments() {
            start(Market::Spot, StreamType::TradeStream, false);
            const std::string padding(SRB::capacity - SRB::metaSize, 'p');
            const auto message = [](unsigned id) {
                std::string text(96, 'z');
                std::memcpy(text.data(), &id, sizeof(id));
                return text;
            };
            const auto waitForAck = [&] {
                until([&] {
                    return server->pcb && !server->pcb->unacked && !server->pcb->unsent;
                });
                return lastStamp;
            };
            constexpr unsigned count = 8000;
            std::vector<std::uint64_t> stamps(count);
            for (unsigned round = 0; round < 2; ++round) {
                send(frame(padding));
                const auto first = waitForAck();
                send(frame(padding));
                const auto second = waitForAck();
                for (unsigned i = 0; i < count; ++i) {
                    const auto before = rxPackets;
                    const bool outOfOrder = i == 4200;
                    if (outOfOrder) {
                        reorder = true;
                        send(frame(message(round * count + i)));
                        check(held && reorder, "expected withheld packet");
                        ++i;
                    }
                    send(frame(message(round * count + i)));
                    until([&] {
                        return server->pcb && !server->pcb->unsent && ((i & 127) != 127 || !server->pcb->unacked);
                    });
                    pump();
                    check(rxPackets == before + 1 + outOfOrder, "expected one TLS record per packet");
                    stamps[i] = lastStamp;
                    if (outOfOrder)
                        stamps[i - 1] = lastStamp;
                }
                waitForAck();
                expect(padding, first);
                expect(padding, second);
                for (unsigned i = 0; i < count; ++i)
                    expect(message(round * count + i), stamps[i]);
                check(ring.empty(), "duplicate after small-segment recovery");
            }
            check(stopClient() == ClientStatus::Ok, "small-segment close");
            check(
                channel().messages == 2 * (count + 2) && channel().heldMax == SRB::capacity &&
                    channel().peakBuffered > TCP_WND / 2 && channel().peakPbufs < PBUF_POOL_SIZE && !channel().rxMissed,
                "small-segment accounting"
            );
            std::cout << "Recovery with " << 2 * count << " small packets, peak pbufs=" << channel().peakPbufs
                      << " buffered=" << channel().peakBuffered
                      << " min advertised bytes=" << (minimumWindow << TCP_RCV_SCALE) << '\n';
            disconnect();
        }

        void backpressure(bool recover) {
            const std::string padding(950000, 'b');
            check(ring.putNowait(padding, 11), "SRB padding");
            start(Market::UsdMFutures, StreamType::DifferenceDepthStream, true);
            const auto message = [](unsigned id) {
                std::string payload(8096, 'm');
                std::memcpy(payload.data(), &id, sizeof(id));
                return payload;
            };
            unsigned sent{};
            auto bytes = frame(message(sent));
            until([&] {
                if (sawZero)
                    return true;
                std::size_t count{};
                if (complete(SSL_write_ex(tls.get(), bytes.data(), bytes.size(), &count))) {
                    check(count == bytes.size(), "short write");
                    ++sent;
                    bytes = frame(message(sent));
                }
                return false;
            });
            check(sent > 200, "missing plaintext headroom or TCP window");
            const auto atZero = sent;
            check(channel().minAdvertised == 0 && channel().zeroWindow, "zero window telemetry");
            if (recover) {
                expect(padding, 11);
                unsigned consumed{};
                until([&] {
                    std::string payload;
                    std::uint64_t ns{};
                    while (ring.getNowait(payload, ns)) {
                        check(consumed < sent && payload == message(consumed) && ns, "invalid record during reopen");
                        ++consumed;
                    }
                    return reopened;
                });
                send(bytes);
                ++sent;
                for (; consumed < sent; ++consumed)
                    expect(message(consumed), 0);
                check(ring.empty(), "duplicate after zero window");
                check(stopClient() == ClientStatus::Ok && channel().heldMax > 1000000, "missing staged data");
                disconnect();
            } else {
                const auto untilTime = Clock::now() + 6s;
                while (client->status() == ClientStatus::Ok && Clock::now() < untilTime)
                    pump();
                check(client->status() == ClientStatus::RingFull, "expected explicit SRB pressure failure");
                disconnect(ClientStatus::RingFull);
                expect(padding, 11);
                check(ring.empty(), "overwrote pending data");
            }
            std::cout << "Observed Zero Window after " << atZero << " records, recovery=" << recover << std::endl;
        }

        void largeMessage() {
            const std::string padding(600000, 'a');
            check(ring.putNowait(padding, 42), "padding");
            start(Market::UsdMFutures, StreamType::TradeStream, false);
            const std::string message(750000, 'b');
            send(frame(message));
            send(frame("after"));
            const auto end = Clock::now() + 100ms;
            while (Clock::now() < end)
                pump();
            check(client->status() == ClientStatus::Ok, "premature pressure failure");
            expect(padding, 42);
            expect(message, 0);
            expect("after", 0);
            disconnect();
            check(ring.empty(), "extra buffered record");
        }

        void isolation() {
            int sockets[2];
            const int output = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 5);
            check(output >= 0 && socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0, "journal socket");
            check(dup2(sockets[0], STDOUT_FILENO) == STDOUT_FILENO, "set journal output");
            start(Market::Spot, StreamType::TradeStream, false);
            check(dup2(output, STDOUT_FILENO) == STDOUT_FILENO, "restore test output");
            close(output);
            close(sockets[0]);
            close(sockets[1]);
            const auto path = std::filesystem::path("/proc") / std::to_string(clientPid()) / "fd";
            std::error_code error;
            unsigned descriptors{};
            for (const auto &entry : std::filesystem::directory_iterator(path, error)) {
                const auto target = std::filesystem::read_symlink(entry.path(), error);
                check(!error && !target.native().starts_with("socket:"), "worker inherited a socket");
                ++descriptors;
            }
            check(!error && descriptors >= 2, "missing worker descriptors");
            auto peer = std::make_unique<PacketLink>();
            auto independent = std::make_unique<PacketLink>();
            peer->cpu = channel().cpu;
            independent->cpu = channel().cpu + 1;
            device.slots[2].requested.store(independent.get());
            device.sync();
            check(!channel().sharedCpu && !independent->sharedCpu, "distinct CPUs");
            device.slots[1].requested.store(peer.get());
            device.sync();
            check(channel().sharedCpu && peer->sharedCpu && !independent->sharedCpu, "overlapping client CPUs");
            send(frame("isolated"));
            expect("isolated", lastStamp);
            check(peer->peerRx && !independent->peerRx && !channel().peerRx, "peer RX notification");
            device.slots[1].requested.store(nullptr);
            device.slots[2].requested.store(nullptr);
            device.sync();
            check(!channel().sharedCpu, "detached CPU still shared");
            disconnect();
        }

        void truncate(bool closing, bool reset) {
            start(Market::Spot, StreamType::TradeStream, false);
            if (closing) {
                receiveClose();
                send(std::string_view("\x88\x02\x03\xe8", 4));
            } else {
                send(std::string_view("\x81\x09partial", 9));
            }
            if (reset) {
                until([&] {
                    return server->readable();
                });
                check(server->pcb && server->pcb->rcv_wnd < TCP_WND, "expected unread client alert");
                server->finish();
            } else {
                check(server->pcb && tcp_shutdown(server->pcb, 0, 1) == ERR_OK, "server TCP half-close");
            }
            const auto end = Clock::now() + 4s;
            while (client->status() == ClientStatus::Ok && Clock::now() < end)
                pump();
            const auto expected = reset ? ClientStatus::Disconnected : ClientStatus::Tls;
            check(client->status() == expected && ring.empty(), "accepted truncated TLS stream");
            check(channel().peerClose == (closing ? 1000 : -1), "WebSocket Close diagnostic");
            std::cout << "TLS truncation closing=" << closing << " reset=" << reset
                      << " flags=" << channel().tlsShutdown << " error=0x" << std::hex << channel().tlsError << std::dec
                      << std::endl;
            check(!(channel().tlsShutdown & SSL_RECEIVED_SHUTDOWN), "unexpected peer close_notify");
            if (reset)
                check(channel().tlsShutdown == SSL_SENT_SHUTDOWN && !channel().tlsError, "RST after local alert");
            else
                check(
                    ERR_GET_REASON(channel().tlsError) == SSL_R_UNEXPECTED_EOF_WHILE_READING,
                    "TLS truncation diagnostic"
                );
            disconnect(expected);
        }

        void tls12() {
            check(SSL_CTX_set_max_proto_version(context.get(), TLS1_2_VERSION), "limit TLS protocol");
            start(Market::UsdMFutures, StreamType::TradeStream, false);
            check(std::string_view(channel().protocol.data()) == "TLSv1.2", "TLS 1.2 not negotiated");
            send(frame("tls12"));
            expect("tls12", lastStamp);
            disconnect();
        }

        void silentPeer() {
            start(Market::Spot, StreamType::TradeStream, false);
            const auto startTime = Clock::now();
            client->channel.get().stop.store(true, std::memory_order_release);
            while (client->status() == ClientStatus::Ok && Clock::now() - startTime < 4s)
                pump();
            check(Clock::now() - startTime >= 2s && client->status() == ClientStatus::Timeout, "silent Close");
            disconnect(ClientStatus::Timeout);
        }

        void checksums() {
            constexpr auto good = RTE_MBUF_F_RX_IP_CKSUM_GOOD | RTE_MBUF_F_RX_L4_CKSUM_GOOD;
            const auto filtered = device.filtered;
            const auto verified = device.tcpVerified;
            for (int i = 0; i < 2; ++i) {
                until([&] {
                    return local->tx.empty();
                });
                const auto payload = "checksum " + std::to_string(i);
                const auto bytes = frame(payload);
                std::size_t count{};
                check(
                    SSL_write_ex(tls.get(), bytes.data(), bytes.size(), &count) && count == bytes.size(),
                    "checksum TLS write"
                );
                auto *segment = local->tx.front();
                check(segment && segment->size > 54 && segment->bytes[23] == 6, "expected a TCP segment");
                const auto copy = [&](std::uint64_t flags, unsigned corrupt) {
                    auto *packet = rte_pktmbuf_alloc(device.pool);
                    check(packet, "no mbuf for checksum test");
                    auto *data = rte_pktmbuf_append(packet, segment->size);
                    check(data, "mbuf for checksum test too small");
                    std::memcpy(data, segment->bytes.data(), segment->size);
                    if (corrupt)
                        data[corrupt] ^= 1;
                    packet->ol_flags = flags;
                    enqueue(packet);
                };
                copy(RTE_MBUF_F_RX_IP_CKSUM_BAD, 0);
                copy(RTE_MBUF_F_RX_L4_CKSUM_BAD, 0);
                copy(0, 24);
                copy(0, 50);
                copy(RTE_MBUF_F_RX_IP_CKSUM_GOOD, 50);
                copy(RTE_MBUF_F_RX_L4_CKSUM_GOOD, 24);
                copy(good, 0);
                local->tx.pop();
                expect(payload, lastStamp);
                check(ring.empty(), "duplicate after checksum failure");
            }
            check(device.filtered == filtered + 4 && device.tcpVerified == verified + 4, "checksum accounting");
        }

        void run() {
            using namespace std::string_view_literals;
            start(Market::Spot, StreamType::TradeStream, false);
            send("\x01\x02he\x89\x02pi"sv);
            std::string pong;
            until([&] {
                pong += readTls();
                return pong.size() == 8;
            });
            check(
                static_cast<unsigned char>(pong[0]) == 0x8a && static_cast<unsigned char>(pong[1]) == 0x82 &&
                    (pong[6] ^ pong[2]) == 'p' && (pong[7] ^ pong[3]) == 'i',
                "masked pong"
            );
            check(ring.empty(), "unexpected fragment");
            send("\x80\x03llo\x81\x02ok"sv);
            const auto completion = lastStamp;
            send(frame("third"));
            const auto third = lastStamp;
            check(completion < third, "distinct packets");
            expect("hello", completion);
            expect("ok", completion);
            expect("third", third);
            checksums();
            check(SSL_key_update(tls.get(), SSL_KEY_UPDATE_REQUESTED) == 1, "TLS key update");
            send(frame("after update"));
            expect("after update", lastStamp);
            reorder = true;
            send(frame("first out of order"));
            check(held && ring.empty(), "missing held segment");
            send(frame("second out of order"));
            const auto gapFill = lastStamp;
            check(!held && !reorder, "gap was not filled");
            expect("first out of order", gapFill);
            expect("second out of order", gapFill);
            const std::string large(23000, 'd');
            reorder = true;
            send(frame(large));
            expect(large, 0);
            check(!reorder && !held, "out-of-order test did not run");
            drop = true;
            send(frame(large));
            expect(large, 0);
            check(!drop && retransmissionNs, "no retransmission");
            check(client->channel.get().rxQueues[3] > 0, "RSS collision routing");
            send(frame("pending"));
            until([&] {
                return !ring.empty();
            });
            check(stopClient(true) == ClientStatus::Ok, "failed to process in-flight message on Close");
            disconnect();
            expect("pending", 0);
            expect("in flight", 0);
            check(ring.empty(), "lost/duplicate delivery");
            auto *bad = rte_pktmbuf_alloc(device.pool);
            check(bad, "mbuf");
            device.receive(bad, 0);
            check(device.badStamp == 1, "missing hardware timestamp accepted");
            rte_pktmbuf_free(bad);
            std::cout << "Synthetic timestamps, TCP loss, reordering, fragmentation and masked Pong passed\n";
        }
};

int main(int argc, char **argv) {
    if (argc == 6 && std::string_view(argv[0]) == "UnhumanClient")
        return Client::worker(argv);
    WsTimestampTest::parser();
    assert(pinThread(0));
    WsTimestampTest test;
    const std::string_view mode = argc == 2 ? argv[1] : "";
    if (mode == "packets")
        test.exhaustion();
    else if (mode == "reset")
        test.reset();
    else if (mode == "rst")
        test.peerReset();
    else if (mode == "tx" || mode == "rx" || mode == "overrun" || mode == "stuck")
        test.packetPressure(mode);
    else if (mode == "control")
        test.controlBurst();
    else if (mode == "untrusted" || mode == "hostname")
        test.rejectCertificate(mode == "hostname");
    else if (mode == "ping")
        test.pingDuringPressure();
    else if (mode == "partial")
        test.partialDrain();
    else if (mode == "small")
        test.smallSegments();
    else if (mode == "large")
        test.largeMessage();
    else if (mode == "silent")
        test.silentPeer();
    else if (mode == "isolation")
        test.isolation();
    else if (mode == "truncate" || mode == "missing-notify" || mode == "alert-reset")
        test.truncate(mode != "truncate", mode == "alert-reset");
    else if (mode == "tls12")
        test.tls12();
    else if (argc == 2)
        test.backpressure(std::string_view(argv[1]) == "recover");
    else
        test.run();
}
