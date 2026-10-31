#include "core/StreamSrv.hpp"
#include "utils/Runtime.hpp"
#include <iostream>
#include <utility>

StreamService::StreamService(
    DataSinkCfg cfg,
    QueueFlagsPool &queueFlagsPool,
    std::atomic<bool> &stopFlag,
    Srbs &srbs,
    FailureState &failure
)
    : cfg(std::move(cfg)),
      qfp(queueFlagsPool),
      stopFlag(stopFlag),
      srbs(srbs),
      failure(failure) {
}

void StreamService::run() {
    try {
        pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);
        for (const auto m : cfg.instruments.getMarkets()) {
            for (const auto st : {StreamType::DifferenceDepthStream, StreamType::TradeStream}) {
                AssetParams ap{m, st, cfg.instruments.getPairs(m), {}};
                tasks.emplace_back([this, ap] {
                    streamLoop(ap);
                });
            }
        }
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }

    for (auto &task : tasks)
        if (task.joinable())
            task.join();

    for (auto &srb : srbs)
        if (srb)
            srb->producerDone.store(true, std::memory_order_release);
}

void StreamService::streamLoop(const AssetParams &ap) {
    const auto i = apSrbIdx(ap.market, ap.streamType);
    auto &srb = *srbs[i];
    auto &qFlags = qfp.getFlags(ap.market, ap.streamType);

    std::unique_ptr<Client> oldCli;
    std::unique_ptr<Client> newCli;
    std::unique_lock overlap(overlapLock, std::defer_lock);

    auto waitForCollector = [&](std::atomic<bool> &request) {
        request.store(true, std::memory_order_release);
        while (request.load(std::memory_order_acquire) && !stopFlag.load(std::memory_order_acquire))
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        return !stopFlag.load(std::memory_order_acquire);
    };

    const auto apStr = std::string(toString(ap.market)) + " " + std::string(toString(ap.streamType));

    try {
        bool cid = false;
        pinThread(cfg.runtimeCfg.clientsCpus[i], cfg.runtimeCfg.pinThreads);

        auto nextRotation = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
        auto overlapDeadline = nextRotation;

        while (!stopFlag.load(std::memory_order_acquire)) {
            try {
                if (!oldCli) {
                    if (!waitForCollector(qFlags.reset))
                        break;
                    oldCli = std::make_unique<Client>(ap, cid, srb, cfg.runtimeCfg);
                    oldCli->run();
                    nextRotation = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                }

                if (qFlags.reconnect.load(std::memory_order_acquire))
                    throw std::runtime_error("WebSocket server requested reconnect or rejected a request");

                if (newCli && qFlags.didWsSwitch.load(std::memory_order_acquire)) {
                    oldCli->close();
                    oldCli = std::move(newCli);
                    cid = oldCli->cid;
                    isWsOverlapping.store(false, std::memory_order_release);
                    overlap.unlock();
                    nextRotation = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                    std::cout << apStr << " websockets switched successfully\n";
                }

                bool progress = oldCli->poll();

                if (newCli)
                    progress = newCli->poll() || progress;

                auto now = std::chrono::steady_clock::now();

                if (newCli && now >= overlapDeadline)
                    throw BufferOverrun("Overlap deadline reached without Python state equality");

                if (!newCli && oldCli->isOpen() && now >= nextRotation && overlap.try_lock()) {
                    std::cout << apStr << " started changing ws\n";
                    isWsOverlapping.store(true, std::memory_order_release);
                    if (!waitForCollector(qFlags.setSwitchingWsMode))
                        break;
                    if (qFlags.reconnect.load(std::memory_order_acquire))
                        throw std::runtime_error("WebSocket server error before overlap");
                    newCli = std::make_unique<Client>(ap, !oldCli->cid, srb, cfg.runtimeCfg);
                    newCli->run();
                    overlapDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.runtimeCfg.overlapTimeoutSeconds);
                }

                if (!progress)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));

            } catch (const BufferOverrun &) {
                overruns[i].fetch_add(1, std::memory_order_relaxed);
                throw;
            } catch (const std::exception &) {
                if (overlap.owns_lock())
                    throw std::runtime_error("Connection failed during overlap; stopped without an unverified cutover");
                if (oldCli) {
                    try {
                        oldCli->close();
                    } catch (...) {
                    }
                    oldCli.reset();
                }

                sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.runtimeCfg.retryDelaySeconds));
            }
        }

        for (auto *cli : {oldCli.get(), newCli.get()})
            if (cli) {
                try {
                    cli->close();
                } catch (...) {
                }
            }
        srb.close();

    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
        srb.close();
        srb.producerDone.store(true, std::memory_order_release);
    }
    if (overlap.owns_lock())
        isWsOverlapping.store(false, std::memory_order_release);
}
