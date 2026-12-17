#include "core/StreamSrv.hpp"
#include "core/FlightRecorder.hpp"
#include "utils/Runtime.hpp"
#include "utils/TimeUtils.hpp"
#include <iostream>
#include <thread>
#include <utility>
#include <vector>


StreamSrv::StreamSrv(
    DataSinkCfg cfg,
    QPool &qPool,
    std::atomic<bool> &stopFlag,
    SrbPool &srbPool,
    FailureState &failure
):
    cfg(std::move(cfg)),
    qPool(qPool),
    stopFlag(stopFlag),
    srbPool(srbPool),
    failure(failure) {
}

void StreamSrv::run() {
    std::vector<std::thread> tasks;

    try {
        pinThread(cfg.sCfg.downstreamCpu);

        for (auto &[key, queue] : qPool.qLookup) {
            AssetParams ap{key.first, key.second, cfg.instruments.getPairs(key.first), {}};
            tasks.emplace_back([this, ap, &queue] {
                std::visit(
                    [&](auto &q) {
                        streamLoop(ap, q);
                    },
                    queue
                );
            });
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }

    for (auto &t : tasks)
        if (t.joinable())
            t.join();

    for (auto &[key, srb] : srbPool.srbPool)
        srb.close();
}

template <class Queue> void StreamSrv::streamLoop(const AssetParams &ap, Queue &q) {
    std::unique_ptr<Client> oldC;
    std::unique_ptr<Client> newC;
    std::unique_lock overlap(overlapLock, std::defer_lock);

    auto closeClient = [](Client *cli) {
        if (cli) {
            try {
                cli->close();
            } catch (...) {
            }
        }
    };

    const auto apStr = std::string(toString(ap.market)) + " " + std::string(toString(ap.streamType));

    try {
        bool cid = false;
        bool reconnect = false;
        pinThread(cfg.sCfg.downstreamCpu);

        std::chrono::steady_clock::time_point deadline{};

        while (!stopFlag.load(std::memory_order_acquire)) {
            try {
                if (!oldC) {
                    oldC = std::make_unique<Client>(ap, cid, srbPool.getSrb(ap.market, ap.streamType, cid), cfg.sCfg);
                    oldC->run(reconnect);
                    reconnect = false;
                    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                }

                for (auto *client : {oldC.get(), newC.get()}) {
                    if (!client)
                        continue;
                    try {
                        client->rethrowIfFailed();
                    } catch (...) {
                        FlightRecorder::emit("detected", client->connectionContext());
                        std::cout << std::format(
                            "{} {} StreamSrv detected failure\n",
                            getUtcIsoTs(),
                            client->connectionContext()
                        );
                        throw;
                    }
                }

                if (newC && q.didWsSwitch.exchange(false, std::memory_order_acq_rel)) {
                    oldC->close();
                    oldC = std::move(newC);
                    cid = oldC->cid;
                    overlap.unlock();
                    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                    std::cout << getUtcIsoTs() << ' ' << apStr << " websockets switched successfully\n";
                }

                if (!newC && oldC->isOpen() && std::chrono::steady_clock::now() >= deadline && overlap.try_lock()) {
                    std::cout << getUtcIsoTs() << ' ' << apStr << " started changing ws\n";
                    newC = std::make_unique<Client>(
                        ap,
                        !oldC->cid,
                        srbPool.getSrb(ap.market, ap.streamType, !oldC->cid),
                        cfg.sCfg
                    );
                    q.setSwitchingWsMode();
                    newC->run();
                }

                std::this_thread::sleep_for(std::chrono::milliseconds(newC ? 10 : 10'000));

            } catch (const BufferOverrun &) {
                throw;
            } catch (const WsTimestampError &) {
                throw;
            } catch (const std::invalid_argument &) {
                throw;
            } catch (const std::exception &) {
                if (overlap.owns_lock())
                    throw std::runtime_error("Connection failed during overlap; stopped without an unverified cutover");
                closeClient(oldC.get());
                oldC.reset();
                reconnect = true;

                sleepWithFlagCheck(stopFlag, std::chrono::seconds(1));
            }
        }

    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }

    for (auto *cli : {oldC.get(), newC.get()}) {
        closeClient(cli);
        try {
            if (cli)
                cli->rethrowIfFailed();
        } catch (...) {
            failure.capture();
            stopFlag.store(true, std::memory_order_release);
        }
    }
    srbPool.getSrb(ap.market, ap.streamType, false).close();
    srbPool.getSrb(ap.market, ap.streamType, true).close();
}
