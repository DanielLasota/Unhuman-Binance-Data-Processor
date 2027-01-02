#include "core/StreamSrv.hpp"
#include "utils/Runtime.hpp"
#include "utils/TimeUtils.hpp"
#include <format>
#include <iostream>
#include <thread>
#include <pthread.h>


using namespace std::chrono_literals;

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

bool StreamSrv::waitForNetwork() {
    initialized.wait();
    return !failure.failed();
}

WorkerResult StreamSrv::run() {
    Dpdk network;
    const bool ready = qPool.qLookup.size() <= 4 && network.start(cfg.sCfg);
    if (!ready) {
        failure.fail("DPDK ENA initialization failed, check hardware RX timestamps and device privileges");
        stopFlag.store(true, std::memory_order_release);
    }
    initialized.count_down();
    if (ready) {
        std::atomic<unsigned> active{};
        struct Controller {
                pthread_t thread{};
                StreamSrv *service;
                Dpdk *network;
                QPool::Queue *queue;
                std::atomic<unsigned> *active;
                AssetParams ap;
        };
        std::array<Controller, 4> tasks{};
        unsigned count{};
        const auto start = [](void *arg) -> void * {
            auto &task = *static_cast<Controller *>(arg);
            std::visit(
                [&](auto &q) {
                    task.service->streamLoop(task.ap, q, *task.network);
                },
                *task.queue
            );
            task.active->fetch_sub(1, std::memory_order_release);
            return nullptr;
        };
        for (auto &[key, queue] : qPool.qLookup) {
            if (stopFlag.load(std::memory_order_acquire))
                break;
            auto &task = tasks[count];
            task =
                {{}, this, &network, &queue, &active, {key.first, key.second, cfg.instruments.getPairs(key.first), {}}};
            ++active;
            if (pthread_create(&task.thread, nullptr, start, &task)) {
                --active;
                failure.fail("Cannot launch WebSocket controller");
                stopFlag.store(true, std::memory_order_release);
                break;
            }
            ++count;
        }
        bool healthy = true;
        while (active.load(std::memory_order_acquire)) {
            if (!healthy) {
                network.quiesce();
            } else if (!network.poll()) {
                healthy = false;
                failure.fail("ENA reset, RX timestamp failure or packet exhaustion, possible gap");
                network.quiesce();
                stopFlag.store(true, std::memory_order_release);
            }
        }
        for (unsigned i = 0; i < count; ++i)
            pthread_join(tasks[i].thread, nullptr);
    }
    for (auto &[key, srb] : srbPool.srbPool)
        srb.close();
    return {};
}

template <class Queue> void StreamSrv::streamLoop(const AssetParams &ap, Queue &q, Dpdk &network) {
    using Clock = std::chrono::steady_clock;
    if (!pinThread(cfg.sCfg.downstreamCpu)) {
        failure.fail("Cannot pin WebSocket controller");
        stopFlag.store(true, std::memory_order_release);
        return;
    }
    std::unique_ptr<Client> oldC;
    std::unique_ptr<Client> newC;
    std::unique_lock overlap(overlapLock, std::defer_lock);
    auto create = [&](bool cid, Clock::time_point &deadline) {
        auto client = std::make_unique<Client>(ap, cid, srbPool.getSrb(ap.market, ap.streamType, cid), cfg.sCfg);
        client->run(network);
        deadline = Clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
        return client;
    };
    auto fatal = [&](ClientStatus status) {
        return status != ClientStatus::Ok && status != ClientStatus::Disconnected && status != ClientStatus::Timeout &&
            status != ClientStatus::Tls;
    };
    auto stop = [&](ClientStatus status) {
        failure.fail(
            std::format(
                "Client failure {} {} status={}, possible gap",
                toString(ap.market),
                toString(ap.streamType),
                static_cast<int>(status)
            )
        );
        stopFlag.store(true, std::memory_order_release);
    };
    bool cid = false;
    bool requestSnapshots{};
    Clock::time_point deadline{}, nextDeadline{};
    while (!stopFlag.load(std::memory_order_acquire)) {
        if (!oldC) {
            oldC = create(cid, deadline);
            requestSnapshots = cfg.sCfg.snapshots && ap.streamType == StreamType::DifferenceDepthStream;
        }
        const auto oldStatus = oldC->status();
        const auto newStatus = newC ? newC->status() : ClientStatus::Ok;
        if (fatal(oldStatus) || fatal(newStatus)) {
            stop(fatal(oldStatus) ? oldStatus : newStatus);
            break;
        }
        if (newC && q.didWsSwitch.exchange(false, std::memory_order_acq_rel)) {
            if (const auto error = oldC->close(); fatal(error)) {
                stop(error);
                break;
            }
            oldC = std::move(newC);
            cid = oldC->cid;
            overlap.unlock();
            deadline = nextDeadline;
            std::cout << std::format(
                "{} Switched | {} {} cid={}\n",
                getUtcIsoTs(),
                toString(ap.market),
                toString(ap.streamType),
                cid
            );
            continue;
        }
        if (oldStatus != ClientStatus::Ok || newStatus != ClientStatus::Ok) {
            if (oldStatus != ClientStatus::Ok)
                oldC.reset();
            if (newStatus != ClientStatus::Ok)
                newC.reset();
            std::cout << std::format(
                "{} Reconnecting | {} {} cid={} | possible gap\n",
                getUtcIsoTs(),
                toString(ap.market),
                toString(ap.streamType),
                oldC ? !cid : cid
            );
            if (!sleepWithFlagCheck(stopFlag, 1s))
                break;
            if (overlap.owns_lock() && !newC)
                newC = create(!cid, nextDeadline);
            continue;
        }
        if (requestSnapshots && oldC->isReceiving()) {
            requestSnapshots = false;
            for (auto &[pair, sequence] : qPool.continuity.at(ap.market))
                sequence.requestSnapshot();
        }
        if (!newC && oldC->isOpen() && (Clock::now() >= deadline || oldC->rotationRequested()) && overlap.try_lock()) {
            if (oldC->rotationRequested())
                std::cout << std::format(
                                 "{} serverShutdown | {} {} cid={}\n",
                                 getUtcIsoTs(),
                                 toString(ap.market),
                                 toString(ap.streamType),
                                 cid
                             )
                          << std::flush;
            q.setSwitchingWsMode();
            newC = create(!cid, nextDeadline);
        }
        std::this_thread::sleep_for(10ms);
    }
    for (auto *client : {oldC.get(), newC.get()})
        if (client)
            if (const auto error = client->close(); fatal(error))
                stop(error);
    for (bool side : {false, true})
        srbPool.getSrb(ap.market, ap.streamType, side).close();
}

template void StreamSrv::streamLoop(const AssetParams &, TradeQueue &, Dpdk &);
template void StreamSrv::streamLoop(const AssetParams &, DepthQueue &, Dpdk &);
