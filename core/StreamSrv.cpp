#include "core/StreamSrv.hpp"
#include "utils/Runtime.hpp"
#include <iostream>
#include <thread>
#include <utility>
#include <vector>


StreamService::StreamService(
    DataSinkCfg cfg,
    QueuePool &queuePool,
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
    std::vector<std::thread> tasks;

    try {
        pinThread(cfg.sCfg.downstreamCpu);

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
    auto &srb = srbPool.getSrb(ap.market, ap.streamType);

    std::mutex mutex;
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
        pinThread(cfg.sCfg.downstreamCpu);

        std::chrono::steady_clock::time_point deadline{};

        while (!stopFlag.load(std::memory_order_acquire)) {
            try {
                if (!oldCli) {
                    oldCli = std::make_unique<Client>(ap, cid, srb, cfg.sCfg);
                    oldCli->run(mutex);
                    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                }

                oldCli->rethrowIfFailed();
                if (newCli)
                    newCli->rethrowIfFailed();

                if (newCli && queue.didWsSwitch.exchange(false, std::memory_order_acq_rel)) {
                    oldCli->close();
                    oldCli = std::move(newCli);
                    cid = oldCli->cid;
                    overlap.unlock();
                    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                    std::cout << apStr << " websockets switched successfully\n";
                }

                auto now = std::chrono::steady_clock::now();

                if (newCli) {
                    if (now >= deadline)
                        throw BufferOverrun("Overlap deadline reached without Python state equality");
                } else if (oldCli->isOpen() && now >= deadline && overlap.try_lock()) {
                    std::cout << apStr << " started changing ws\n";
                    newCli = std::make_unique<Client>(ap, !oldCli->cid, srb, cfg.sCfg);
                    queue.setSwitchingWsMode();
                    newCli->run(mutex);

                    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.sCfg.wsOverlapS);
                }

                std::this_thread::sleep_for(std::chrono::milliseconds(1));

            } catch (const BufferOverrun &) {
                throw;
            } catch (const std::invalid_argument &) {
                throw;
            } catch (const std::exception &) {
                if (overlap.owns_lock())
                    throw std::runtime_error("Connection failed during overlap; stopped without an unverified cutover");
                closeClient(oldCli.get());
                oldCli.reset();

                sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.sCfg.uploadRetryIntervalS));
            }
        }

    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }

    for (auto *cli : {oldCli.get(), newCli.get()}) {
        closeClient(cli);
        try {
            if (cli)
                cli->rethrowIfFailed();
        } catch (...) {
            failure.capture();
            stopFlag.store(true, std::memory_order_release);
        }
    }
    srb.close();
}
