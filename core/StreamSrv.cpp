#include "core/StreamSrv.hpp"
#include "utils/Runtime.hpp"
#include <iostream>
#include <utility>


StreamService::StreamService(
    DataSinkCfg cfg,
    QueuePoolDataSink &queuePool,
    std::atomic<bool> &stopFlag,
    SrbPool &srbPool,
    FailureState &failure
):
    cfg(std::move(cfg)),
    queuePool(queuePool),
    stopFlag(stopFlag),
    srbPool(srbPool),
    failure(failure) {
}

void StreamService::run() {
    try {
        pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);

        for (const auto m : cfg.instruments.getMarkets()) {
            for (const auto st : {StreamType::DifferenceDepthStream, StreamType::TradeStream}) {
                AssetParams ap{m, st, cfg.instruments.getPairs(m), {}};
                tasks.emplace_back([this, ap] {
                    std::visit(
                        [&](auto *queue) {
                            streamLoop(ap, *queue);
                        },
                        *queuePool.getQueue(ap.market, ap.streamType)
                    );
                });
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }

    for (auto &t : tasks)
        if (t.joinable())
            t.join();

    for (auto *srb : srbPool.srbs)
        srb->producerDone.store(true, std::memory_order_release);
}

template <class Queue> void StreamService::streamLoop(const AssetParams &ap, Queue &queue) {
    const auto i = apSrbIdx(ap.market, ap.streamType);
    auto &srb = srbPool.getSrb(ap.market, ap.streamType);

    std::unique_ptr<Client> oldCli;
    std::unique_ptr<Client> newCli;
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
        pinThread(cfg.runtimeCfg.clientsCpus[i], cfg.runtimeCfg.pinThreads);

        std::chrono::steady_clock::time_point deadline{};

        while (!stopFlag.load(std::memory_order_acquire)) {
            try {
                if (!oldCli) {
                    oldCli = std::make_unique<Client>(ap, cid, srb, cfg.runtimeCfg);
                    oldCli->run();
                    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                }

                if (newCli && queue.didWsSwitch.exchange(false, std::memory_order_acq_rel)) {
                    oldCli->close();
                    oldCli = std::move(newCli);
                    cid = oldCli->cid;
                    overlap.unlock();
                    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                    std::cout << apStr << " websockets switched successfully\n";
                }

                bool progress = oldCli->poll();

                if (newCli)
                    progress = newCli->poll() || progress;

                auto now = std::chrono::steady_clock::now();

                if (newCli) {
                    if (now >= deadline)
                        throw BufferOverrun("Overlap deadline reached without Python state equality");
                } else if (oldCli->isOpen() && now >= deadline && overlap.try_lock()) {
                    std::cout << apStr << " started changing ws\n";
                    newCli = std::make_unique<Client>(ap, !oldCli->cid, srb, cfg.runtimeCfg);
                    newCli->run();

                    queue.setSwitchingWsMode();

                    deadline =
                        std::chrono::steady_clock::now() + std::chrono::seconds(cfg.runtimeCfg.overlapTimeoutSeconds);
                }

                if (!progress)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));

            } catch (const BufferOverrun &) {
                overruns[i].fetch_add(1, std::memory_order_relaxed);
                throw;
            } catch (const std::exception &) {
                if (overlap.owns_lock())
                    throw std::runtime_error("Connection failed during overlap; stopped without an unverified cutover");
                closeClient(oldCli.get());
                oldCli.reset();

                sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.runtimeCfg.retryDelaySeconds));
            }
        }

        for (auto *cli : {oldCli.get(), newCli.get()})
            closeClient(cli);
        srb.close();

    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
        srb.close();
        srb.producerDone.store(true, std::memory_order_release);
    }
}
