#include "core/QFeeder.hpp"
#include "core/LatencyWindow.hpp"
#include "core/QPool.hpp"
#include "core/SrbPool.hpp"
#include "utils/Runtime.hpp"


QFeeder::QFeeder(QPool &qPool, SrbPool &srbPool, const int cpu):
    qPool(qPool),
    srbPool(srbPool),
    cpu(cpu) {
}

void QFeeder::run() {
    pinThread(cpu);
    std::string msg;
    std::uint64_t ts;
    bool allDone;
    std::array<std::uint64_t, 12> previous{};
    const auto sample = [&](const SRB &srb, std::size_t lane) {
        const auto bucket = ts / FlightRecorder::windowNs;
        if (previous[lane] != bucket) {
            previous[lane] = bucket;
            FlightRecorder::sendSample(
                std::array<std::uint64_t, 6>{'F', lane, ts, srb.consumedPosition(), epochNs(), 0}
            );
        }
    };

    do {
        allDone = true;
        for (auto &[key, queue] : qPool.qLookup) {
            std::visit(
                [&](auto &q) {
                    auto &srb0 = srbPool.getSrb(key.first, key.second, false);
                    auto &srb1 = srbPool.getSrb(key.first, key.second, true);

                    for (std::size_t i = 0; i < 16; ++i) {
                        if (srb0.getNowait(msg, ts)) {
                            if (FlightRecorder::active())
                                sample(srb0, 2 * apSrbIdx(key.first, key.second));
                            ts = key.first == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
                            q.put(msg, ts, false);
                        }
                        if (srb1.getNowait(msg, ts)) {
                            if (FlightRecorder::active())
                                sample(srb1, 2 * apSrbIdx(key.first, key.second) + 1);
                            ts = key.first == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
                            q.put(msg, ts, true);
                        }
                    }
                    if (!srb0.producerDone.load(std::memory_order_acquire) || !srb0.empty() ||
                        !srb1.producerDone.load(std::memory_order_acquire) || !srb1.empty())
                        allDone = false;
                },
                queue
            );
        }
    } while (!allDone);
}
