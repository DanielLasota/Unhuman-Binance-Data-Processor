#include "core/QueueFeeder.hpp"
#include "core/QueuePool.hpp"
#include "core/SrbPool.hpp"
#include "utils/Runtime.hpp"
#include <array>


QueueFeeder::QueueFeeder(QueuePool &queuePool, SrbPool &srbPool, const sCfg &sCfg):
    queuePool(queuePool),
    srbPool(srbPool),
    runtimeCfg(sCfg) {
}

void QueueFeeder::run() {
    pinThread(runtimeCfg.downstreamCpu);
    constexpr std::uint64_t receiveToleranceNs = 50'000'000;
    std::string msg;
    std::uint64_t ts;
    bool cid;
    bool allDone;
    std::array<bool, 6> nextCid{};

    do {
        allDone = true;
        for (auto &[key, queue] : queuePool.qLookup) {
            std::visit(
                [&](auto &q) {
                    auto &srbA = srbPool.getSrb(key.first, key.second, false);
                    auto &srbB = srbPool.getSrb(key.first, key.second, true);
                    auto &next = nextCid[apSrbIdx(key.first, key.second)];

                    for (std::size_t i = 0; i < 64; ++i) {
                        std::uint64_t tsA;
                        std::uint64_t tsB;
                        const bool hasA = srbA.peekTimestamp(tsA);
                        const bool hasB = srbB.peekTimestamp(tsB);
                        if (!hasA && !hasB)
                            break;
                        bool takeB = hasB && (!hasA || next);
                        if (hasA && hasB) {
                            if (tsA < tsB && tsB - tsA > receiveToleranceNs)
                                takeB = false;
                            else if (tsB < tsA && tsA - tsB > receiveToleranceNs)
                                takeB = true;
                        }
                        auto &srb = takeB ? srbB : srbA;
                        if (!srb.getNowait(msg, ts, cid))
                            throw std::logic_error("SRB record disappeared after peek");
                        next = !takeB;
                        ts = key.first == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
                        q.put(msg, ts, cid);
                    }
                    if (!srbA.producerDone.load(std::memory_order_acquire) || !srbA.empty() ||
                        !srbB.producerDone.load(std::memory_order_acquire) || !srbB.empty())
                        allDone = false;
                },
                queue
            );
        }
    } while (!allDone);
}
