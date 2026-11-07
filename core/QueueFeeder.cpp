#include "core/QueueFeeder.hpp"
#include "core/QueuePool.hpp"
#include "core/SrbPool.hpp"
#include "utils/Runtime.hpp"


QueueFeeder::QueueFeeder(QueuePoolDataSink &queuePool, SrbPool &srbPool, const RuntimeCfg &runtimeCfg):
    queuePool(queuePool),
    srbPool(srbPool),
    runtimeCfg(runtimeCfg) {
}

void QueueFeeder::run() {
    pinThread(runtimeCfg.downstreamCpu, runtimeCfg.pinThreads);
    std::string msg;
    std::uint64_t ts;
    bool cid;
    bool allDone;

    do {
        allDone = true;
        for (const auto &[key, queue] : queuePool.queueLookup) {
            std::visit(

                [&](auto *q) {
                    if (q->pairsAmount == 0) [[unlikely]]
                        return;

                    auto &srb = srbPool.getSrb(key.first, key.second);

                    for (std::size_t i = 0; i < 64 && srb.getNowait(msg, ts, cid); ++i) {
                        ts = key.first == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
                        q->put(msg, ts, cid);
                    }
                    if (!srb.producerDone.load(std::memory_order_acquire) || !srb.empty())
                        allDone = false;
                },
                queue
            );
        }
    } while (!allDone);
}
