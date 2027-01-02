#include "test/test/LoopbackHttps.hpp"
#include "core/DataCollector.hpp"
#include "core/QFeeder.hpp"
#include "core/SnapshotSrv.hpp"
#include "core/StreamSrv.hpp"
#include <openssl/pem.h>
#include <charconv>
#include <format>


class RotationTest : public IngressFixture {
    private:
        struct Peer {
                Peer(PacketLink &link, SSL_CTX *context):
                    tcp(link),
                    tls(SSL_new(context), SSL_free) {
                    auto *bio = tcp.makeBio();
                    check(tls && bio, "server BIO");
                    SSL_set_bio(tls.get(), bio, bio);
                    SSL_set_accept_state(tls.get());
                }

                Tcp tcp;
                std::unique_ptr<SSL, decltype(&SSL_free)> tls;
                std::string request;
                bool established{};
                bool open{};
                bool closing{};
                bool answered{};
                unsigned pongs{};
        };

        std::array<std::unique_ptr<Peer>, 8> peers;
        std::array<unsigned, 8> accepted{};
        std::array<std::uint16_t, 8> ports{};
        std::array<unsigned, 4> received{};
        std::array<unsigned, 4> sent{};
        unsigned maxConcurrent{};
        unsigned pings{};
        unsigned pongs{};
        unsigned closes{};
        unsigned rotations{};
        std::array<unsigned, 4> batches{64, 64, 64, 64};
        std::chrono::microseconds interval{};
        Clock::time_point origin{};
        std::uint64_t originNs{};
        std::chrono::nanoseconds maxLate{};

        static std::string event(unsigned lane, unsigned id) {
            const auto key = lane % 2 ? "depth@100ms" : "trade";
            auto fields =
                lane % 2 ? std::format("\"U\":{},\"u\":{},\"pu\":{}", id, id, id - 1) : std::format("\"t\":{}", id);
            return std::format(
                R"({{"stream":"btcusdt@{}","data":{{"E":{},"s":"BTCUSDT",{},"a":[],"b":[]}}}})",
                key,
                id,
                fields
            );
        }

        static void write(Peer &peer, std::string_view message) {
            std::size_t bytes{};
            ERR_clear_error();
            check(
                SSL_write_ex(peer.tls.get(), message.data(), message.size(), &bytes) == 1 && bytes == message.size(),
                "server TLS write"
            );
        }

        void advance(Peer &peer, unsigned slot) {
            if (peer.tcp.eof || !peer.tcp.ready())
                peer.closing = true;
            if (peer.answered || !peer.tcp.readable() || !peer.tcp.ready() || peer.tcp.eof)
                return;
            auto *ssl = peer.tls.get();
            ERR_clear_error();
            if (!peer.established) {
                const auto rc = SSL_accept(ssl);
                if (rc != 1) {
                    check(SSL_get_error(ssl, rc) == SSL_ERROR_WANT_READ, "SSL_accept");
                    return;
                }
                const auto *name = SSL_get_servername(ssl, TLSEXT_NAMETYPE_host_name);
                check(
                    name && std::string_view(name) == (slot < 4 ? "stream.binance.com" : "fstream.binance.com"),
                    "wrong SNI"
                );
                peer.established = true;
            }
            std::array<char, 4096> buffer;
            std::size_t bytes{};
            const int rc = SSL_read_ex(ssl, buffer.data(), buffer.size(), &bytes);
            if (!rc) {
                check(SSL_get_error(ssl, rc) == SSL_ERROR_WANT_READ, "SSL_read");
                return;
            }
            peer.request.append(buffer.data(), bytes);
            auto &request = peer.request;
            if (!peer.open) {
                if (!request.contains("\r\n\r\n"))
                    return;
                const std::string prefix = "Sec-WebSocket-Key: ";
                auto start = request.find(prefix);
                check(start != request.npos && request.contains(slot % 4 < 2 ? "@trade" : "@depth@100ms"), "URL");
                start += prefix.size();
                const auto key = request.substr(start, request.find("\r\n", start) - start);
                write(
                    peer,
                    "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                    "Sec-WebSocket-Accept: " +
                        websocketAccept(key) + "\r\n\r\n"
                );
                peer.open = true;
                request.clear();
                ++accepted[slot];
                if (!rotations && slot == 1 && accepted[slot] == 1) {
                    write(peer, std::string_view("\x88\x02\x03\xe8", 4));
                    peer.closing = true;
                }
                return;
            }
            while (request.size() >= 6) {
                const auto *data = reinterpret_cast<const unsigned char *>(request.data());
                const unsigned size = data[1] & 127;
                check((data[1] & 128) && size <= 125, "control header");
                if (request.size() < 6 + size)
                    return;
                if (data[0] == 0x88) {
                    check(size == 2 && (data[2] ^ data[6]) == 3 && (data[3] ^ data[7]) == 232, "Close status");
                    if (!peer.closing)
                        write(peer, std::string_view("\x88\x02\x03\xe8", 4));
                    ERR_clear_error();
                    const auto result = SSL_shutdown(ssl);
                    check(result >= 0 || SSL_get_error(ssl, result) == SSL_ERROR_WANT_READ, "server close_notify");
                    peer.closing = true;
                    peer.answered = true;
                    ++closes;
                    return;
                }
                check(data[0] == 0x8a && size == 1 && (data[2] ^ data[6]) == 'X', "masked Pong");
                ++pongs;
                ++peer.pongs;
                request.erase(0, 6 + size);
            }
        }

        void step() {
            pump();
            unsigned live{};
            for (unsigned slot = 0; slot < peers.size(); ++slot) {
                auto &peer = peers[slot];
                if (!peer)
                    continue;
                if (!device.links[slot] || device.links[slot]->port != ports[slot]) {
                    peer.reset();
                    continue;
                }
                ++live;
                advance(*peer, slot);
            }
            maxConcurrent = std::max(maxConcurrent, live);
            check(live <= 5 && server->status() == ClientStatus::Ok, "overlap or server error");
        }

        void drain(QPool &queues) {
            std::size_t charge{};
            for (auto &[key, queue] : queues.qLookup) {
                const unsigned lane =
                    (key.first == Market::UsdMFutures ? 2 : 0) + (key.second == StreamType::DifferenceDepthStream);
                std::visit(
                    [&](auto &q) {
                        while (!q.empty()) {
                            const auto record = q.getNowait(&charge);
                            auto expected = event(lane, ++received[lane]);
                            expected.pop_back();
                            check(
                                record.starts_with(expected + ",\"_E\":") && record.ends_with('}'),
                                "gap, duplicate, order or timestamp error"
                            );
                        }
                    },
                    queue
                );
            }
            queues.released.fetch_add(charge, std::memory_order_release);
        }

        bool burst(bool archive) {
            for (unsigned lane = 0; lane < 4; ++lane) {
                const auto &peer = peers[2 * lane];
                if (!peer || !peer->open || peer->closing)
                    return false;
            }
            if (origin == Clock::time_point{}) {
                originNs = epochNs();
                origin = Clock::now();
            }
            for (unsigned lane = 0; lane < 4; ++lane) {
                auto &peer = *peers[2 * lane];
                const auto batch = batches[lane];
                if (sent[lane] == 768 * batch || (!archive && sent[lane] - received[lane] >= 2048) ||
                    tcp_sndbuf(peer.tcp.pcb) < 16384)
                    continue;
                const auto due = origin + interval * (sent[lane] / batch);
                if (interval != 0us && Clock::now() < due)
                    continue;
                std::string frames;
                for (unsigned i = 0; i < batch; ++i)
                    frames += frame(event(lane, ++sent[lane]));
                frames += "\x89\x01X";
                if (interval != 0us)
                    maxLate = std::max(maxLate, Clock::now() - due);
                write(peer, frames);
                ++pings;
            }
            return pings == 4 * 768 && pongs == pings && (archive || received == sent);
        }

        void reuse(QPool &queues) {
            auto await = [&](auto ready, auto deadline) {
                while (!ready()) {
                    step();
                    if ((++iterations & 63) == 0) {
                        drain(queues);
                        check(Clock::now() < deadline, "CID reuse or session age timeout");
                    }
                }
            };
            auto &first = peers[0];
            await(
                [&] {
                    return first && first->open;
                },
                Clock::now() + 8s
            );
            for (unsigned turn = 0; turn < rotations; ++turn) {
                auto &current = peers[turn & 1];
                auto &next = peers[1 - (turn & 1)];
                if (turn != 1)
                    write(*current, frame(R"({"stream":"!serverShutdown","data":{"e":"serverShutdown","T":1}})"));
                await(
                    [&] {
                        return next && next->open;
                    },
                    Clock::now() + (turn == 1 ? 2s : 8s)
                );
                if (!turn) {
                    const auto time = Clock::now() + 3300ms;
                    await(
                        [&] {
                            return Clock::now() >= time;
                        },
                        time + 2s
                    );
                }
                const auto bytes = frame(event(0, ++sent[0])) + "\x89\x01X";
                write(*current, bytes);
                write(*next, bytes);
                pings += 2;
                await(
                    [&] {
                        return !current && sent == received && pings == pongs;
                    },
                    Clock::now() + 8s
                );
            }
            write(*peers[rotations & 1], frame(event(0, ++sent[0])));
            await(
                [&] {
                    return sent == received;
                },
                Clock::now() + 8s
            );
        }

        void shutdownBurst(QPool &queues) {
            const auto until = Clock::now() + 15s;
            auto &peer = peers[0];
            while (!pongs) {
                step();
                check(Clock::now() < until, "pressure Pong timeout");
                if (!peer || !peer->open || pings || tcp_sndbuf(peer->tcp.pcb) < 16384)
                    continue;
                std::string frames;
                for (unsigned i = 0; i < 64; ++i)
                    frames += frame(event(0, ++sent[0]));
                if (sent[0] == 35840) {
                    frames += "\x89\x01X";
                    ++pings;
                }
                write(*peer, frames);
            }
            const auto &queue = std::get<TradeQueue>(*queues.getQueue(Market::Spot, StreamType::TradeStream));
            check(queue.qsize() < sent[0] - 12000 && queue.qsize() > 20000, "missing collector backpressure");
        }

    public:
        void schedule(char **args) {
            auto number = [](const char *text, unsigned minimum, unsigned maximum) {
                unsigned value{};
                const auto end = text + std::strlen(text);
                auto [ptr, error] = std::from_chars(text, end, value);
                check(error == std::errc{} && ptr == end && value >= minimum && value <= maximum, "burst schedule");
                return value;
            };
            interval = std::chrono::microseconds(number(args[0], 0, 10000));
            for (unsigned i = 0; i < 4; ++i)
                batches[i] = number(args[1 + i], 1, 64);
        }

        void run(int lifetime, bool pressure, unsigned switches, bool shutdown, bool archive) {
            rotations = switches;
            char certificate[] = "rotation-cert-XXXXXX";
            const int file = mkstemp(certificate);
            check(file >= 0, "test trust file");
            auto *output = fdopen(file, "w");
            check(
                output && PEM_write_X509(output, SSL_CTX_get0_certificate(context.get())) == 1 && !fclose(output),
                "freeze test certificate"
            );
            cfg.caFile = certificate;
            tcp_arg(listener, this);
            tcp_accept(listener, [](void *arg, tcp_pcb *connection, err_t error) -> err_t {
                auto &test = *static_cast<RotationTest *>(arg);
                const unsigned slot = connection->remote_port & 7;
                auto &peer = test.peers[slot];
                check(error == ERR_OK && !peer && test.ports[slot] != connection->remote_port, "flow reuse");
                test.ports[slot] = connection->remote_port;
                peer = std::make_unique<Peer>(*test.local, test.context.get());
                peer->tcp.configure(connection);
                peer->tcp.established = true;
                peer->tcp.incoming = 1;
                return ERR_OK;
            });

            DataSinkCfg config;
            config.instruments.spot.pairs = config.instruments.usdMFutures.pairs = {"btcusdt"};
            if (rotations || shutdown) {
                config.instruments.usdMFutures.pairs.clear();
                config.instruments.spot.streamTypes = {StreamType::TradeStream};
            }
            config.sCfg = cfg;
            config.sCfg.snapshots = !pressure && !rotations && !shutdown;
            config.sCfg.cliCpus = {1, 3, 1, 3, 1, 3};
            config.sCfg.downstreamCpu = 2;
            config.time.wsLifetimeSeconds = pressure || shutdown ? 82800 : lifetime;
            if (archive) {
                config.saveTarget = SaveTargetEnum::Zip;
                config.sCfg.savePath = ".";
                config.time.fileDurationSeconds = 1;
                interval = 3ms;
                batches = {2, 48, 4, 24};
            }
            if (!httpsDestination.empty()) {
                config.saveTarget = SaveTargetEnum::Backblaze;
                config.sCfg.nonDpdkNic.address = "127.0.0.2";
                config.blobConnParams =
                    BlobConnParams{"dummy", "fixture", "https://s3.us-west-001.backblazeb2.com", "test"};
                config.sCfg.snapshots = true;
                config.sCfg.uploadRetryIntervalS = 1;
                config.time.snapshotIntervalSeconds = 3600;
                config.time.fileDurationSeconds = 2;
                interval = 12ms;
            }
            QPool queues(config);
            SrbPool rings(config);
            std::atomic<bool> stop{};
            FailureState failure;
            QFeeder feeder(queues, rings, 2, stop);
            if (shutdown)
                feeder.budget = 4 * SRB::capacity;
            StreamSrv service(config, queues, stop, rings, failure);
            std::jthread consumer([&] {
                check(feeder.run().has_value(), "queue admission");
            });
            std::atomic<bool> collectorStop{};
            std::jthread snapshots;
            if (!httpsDestination.empty())
                snapshots = std::jthread([&] {
                    SnapshotSrv service(config, stop, queues);
                    check(service.run().has_value(), "snapshot failure");
                });
            std::jthread collector;
            if (archive)
                collector = std::jthread([&] {
                    DataCollector sink(config, queues, collectorStop);
                    check(sink.run().has_value(), "archival failure");
                });
            std::vector<std::jthread> tasks;
            std::atomic<unsigned> active{};
            const auto begin = Clock::now();
            for (auto &[key, queue] : queues.qLookup) {
                AssetParams ap{key.first, key.second, {"btcusdt"}, {}};
                ++active;
                tasks.emplace_back([&, ap] {
                    std::visit(
                        [&](auto &q) {
                            service.streamLoop(ap, q, device);
                        },
                        queue
                    );
                    active.fetch_sub(1, std::memory_order_release);
                });
            }
            auto next = begin;
            auto progress = begin + 60s;
            bool reconnect{};
            bool notice{}, early{};
            unsigned done{};
            if (rotations || shutdown) {
                if (rotations)
                    reuse(queues);
                else
                    shutdownBurst(queues);
                stop.store(true, std::memory_order_release);
            }
            while (active.load(std::memory_order_acquire)) {
                step();
                if (rotations || shutdown)
                    continue;
                if (pressure) {
                    if ((++iterations & 15) == 0) {
                        check(Clock::now() < begin + 40s, "concurrent burst timeout");
                        if (!archive)
                            drain(queues);
                        if (!stop.load() && burst(archive))
                            stop.store(true, std::memory_order_release);
                    }
                    continue;
                }
                if ((++iterations & 255) != 0)
                    continue;
                const auto now = Clock::now();
                check(now < begin + std::chrono::seconds(lifetime) + 25s, "rotation timeout");
                if (now < next || stop.load())
                    continue;
                if (now >= progress) {
                    std::cout << "Runtime " << std::chrono::duration_cast<std::chrono::seconds>(now - begin).count()
                              << "s messages=" << received[0] << " pongs=" << pongs << " RX=" << rxPackets << std::endl;
                    progress = now + 60s;
                }
                next = now + 50ms;
                drain(queues);
                if (lifetime == 4 && !notice && accepted[0] == 2 && peers[0] && peers[0]->pongs) {
                    write(*peers[0], frame(R"({"stream":"!serverShutdown","data":{"e":"serverShutdown","T":1}})"));
                    notice = true;
                }
                if (notice && accepted[1] && now < begin + 4s)
                    early = true;
                if (!reconnect && sent[0] >= 4 && received[0] == sent[0] && peers[0] && peers[0]->pongs) {
                    write(*peers[0], std::string_view("\x88\x02\x03\xe8", 4));
                    peers[0]->closing = true;
                    reconnect = true;
                }
                bool rotated = reconnect && accepted[0] == 2;
                for (unsigned lane = 0; lane < 4; ++lane) {
                    auto &a = peers[2 * lane];
                    auto &b = peers[2 * lane + 1];
                    rotated &= !a && b && b->open && b->pongs;
                    if (received[lane] != sent[lane])
                        continue;
                    bool send = false;
                    for (const auto *peer : {a.get(), b.get()})
                        send |= peer && peer->open && !peer->closing;
                    if (!send)
                        continue;
                    const auto message = frame(event(lane, ++sent[lane]));
                    for (auto *peer : {a.get(), b.get()}) {
                        if (!peer || !peer->open || peer->closing)
                            continue;
                        const bool ping = !peer->pongs || sent[lane] % 400 == 0;
                        write(*peer, ping ? message + "\x89\x01X" : message);
                        pings += ping;
                    }
                }
                if (rotated && ++done == 3) {
                    const auto end = Clock::now() + 2s;
                    while (sent != received && Clock::now() < end) {
                        step();
                        drain(queues);
                    }
                    stop.store(true, std::memory_order_release);
                }
            }
            tasks.clear();
            consumer.join();
            if (snapshots.joinable())
                snapshots.join();
            if (archive) {
                collectorStop.store(true, std::memory_order_release);
                collector.join();
                for (auto &[key, queue] : queues.qLookup)
                    std::visit(
                        [](auto &q) {
                            check(q.empty(), "pending messages after final save");
                        },
                        queue
                    );
            } else
                drain(queues);
            check(unlink(certificate) == 0, "release test certificate");
            if (shutdown) {
                std::cout << "Shutdown under pressure sent=" << sent[0] << " received=" << received[0]
                          << " status=" << failure.message() << std::endl;
                check(!failure.failed() && sent == received && closes == 1, "incomplete final drain");
                return;
            }
            if (rotations) {
                check(!failure.failed() && maxConcurrent == 2 && sent == received, "CID handoff failed");
                check(closes == rotations + 1 && pongs == 2 * rotations, "unexpected reconnect or missing control");
                check(accepted[0] == rotations / 2 + 1 && accepted[1] == (rotations + 1) / 2, "CID counts");
                std::cout << rotations << " rotations with CID reuse, " << pongs << " Pongs, no gaps\n";
                return;
            }
            if (pressure) {
                check(
                    !failure.failed() && maxConcurrent == 4 && (archive || sent == received),
                    "burst delivery failed"
                );
                check(closes == 4 && pongs == 3072 && pongs == pings && ackPackets > pongs, "control starvation");
                for (unsigned i = 0; i < 8; ++i)
                    check(accepted[i] == 1 - i % 2, "unexpected reconnect");
                std::cout << "scheduled=" << originNs << " maxLate=" << maxLate.count() << std::endl;
                std::cout << "Four concurrent WSS, " << (archive ? "sent [" : "sent=received [") << sent[0] << ','
                          << sent[1] << ',' << sent[2] << ',' << sent[3] << "] pongs=" << pongs << " RX=" << rxPackets
                          << " ACK=" << ackPackets << std::endl;
                return;
            }
            check(!failure.failed() && maxConcurrent == 5 && done == 3 && sent == received, "rotation failed");
            for (auto market : {Market::Spot, Market::UsdMFutures})
                check(queues.continuity.at(market).at("btcusdt").beginSnapshot(), "missing initial snapshot request");
            for (auto &[key, queue] : queues.qLookup)
                std::visit(
                    [](auto &q) {
                        check(q.acceptedCid && !q.didWsSwitch.load(), "switch not consumed");
                    },
                    queue
                );
            for (unsigned i = 0; i < 8; ++i)
                check(accepted[i] == (i < 2 ? 2 : 1), "missing or extra connection");
            check(pongs == pings, "missing pong");
            check(closes == 10, "missing Close");
            check(lifetime != 4 || early, "serverShutdown did not trigger early rotation");
            std::cout << "Four WSS, reconnect and serialized rotations, synthetic RX timestamps, sent=received ["
                      << sent[0] << ',' << sent[1] << ',' << sent[2] << ',' << sent[3] << "] pings=" << pings
                      << " pongs=" << pongs << " RX=" << rxPackets << " ACK=" << ackPackets << std::endl;
        }
};

int main(int argc, char **argv) {
    if (argc == 6 && std::string_view(argv[0]) == "UnhumanClient")
        return Client::worker(argv);
    int lifetime = 4;
    if (argc == 3 && std::string_view(argv[1]) == "cloud")
        useLoopbackHttps(argv[2]);
    const bool archive = !httpsDestination.empty() || (argc == 2 && std::string_view(argv[1]) == "archive");
    const bool pressure = archive || ((argc == 2 || argc == 7) && std::string_view(argv[1]) == "burst");
    const bool shutdown = argc == 2 && std::string_view(argv[1]) == "shutdown";
    unsigned rotations{};
    if (argc == 3 && std::string_view(argv[1]) == "reuse") {
        const auto end = argv[2] + std::strlen(argv[2]);
        auto [ptr, error] = std::from_chars(argv[2], end, rotations);
        check(error == std::errc{} && ptr == end && rotations >= 2 && rotations <= 5000, "switch count");
        lifetime = 3;
    } else if (argc == 2 && !pressure && !shutdown) {
        const auto end = argv[1] + std::strlen(argv[1]);
        auto [ptr, error] = std::from_chars(argv[1], end, lifetime);
        check(error == std::errc{} && ptr == end && lifetime >= 4 && lifetime <= 82800, "lifetime");
    } else
        check(argc == 1 || pressure || shutdown, "invalid arguments");
    assert(pinThread(0));
    RotationTest test;
    if (pressure && argc == 7)
        test.schedule(argv + 2);
    test.run(lifetime, pressure, rotations, shutdown, archive);
}
