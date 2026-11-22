#include "core/QueueFeeder.hpp"
#include "core/QueuePool.hpp"
#include "core/SrbPool.hpp"
#include "utils/Runtime.hpp"
#include <cassert>
#include <iostream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <sched.h>
#endif


DataSinkCfg makeCfg() {
    DataSinkCfg cfg;
    cfg.instruments.spot.pairs = {"btcusdt", "ethusdt"};
    cfg.sCfg.srbCapacityBytes = 65536;
    cfg.sCfg.connTimeOutS = 15;
    cfg.sCfg.uploadRetryIntervalS = 5;
    cfg.sCfg.emergencyRetryIntervalS = 3600;
#ifdef _WIN32
    cfg.sCfg.downstreamCpu = static_cast<int>(GetCurrentProcessorNumber());
#else
    cfg.sCfg.downstreamCpu = sched_getcpu();
#endif
    cfg.sCfg.cliCpus.fill(cfg.sCfg.downstreamCpu);
    return cfg;
}

std::string tradeMessage(std::size_t i) {
    return "{\"stream\":\"btcusdt@trade\",\"data\":{\"s\":\"BTCUSDT\",\"t\":" + std::to_string(i) + "}}";
}

std::string depthMessage(std::size_t i, bool cid) {
    return "{\"stream\":\"" + std::string(i % 2 ? "ethusdt" : "btcusdt") +
        "@depth@100ms\",\"data\":{\"E\":" + std::to_string(cid ? 23 : 17) + ",\"u\":" + std::to_string(i) + "}}";
}

void checkMerge(int order) {
    auto cfg = makeCfg();
    cfg.instruments.usdMFutures.pairs = cfg.instruments.spot.pairs;
    QueuePool queuePool(cfg);
    SrbPool srbPool(cfg);
    assert(srbPool.srbs.size() == 8);
    constexpr std::size_t count = 130;
    for (auto &[key, queue] : queuePool.qLookup) {
        std::visit(
            [](auto &q) {
                q.setSwitchingWsMode();
            },
            queue
        );
        for (bool cid : {false, true}) {
            auto &srb = srbPool.getSrb(key.first, key.second, cid);
            for (std::size_t i = 0; i < count; ++i) {
                const auto offset = order == 0 ? static_cast<unsigned>(cid)
                    : order == 1               ? 0U
                                               : static_cast<unsigned>(!cid);
                const auto ts = order == 1 ? 1000000 : 1000000 + i * 2000 + offset;
                const auto msg = key.second == StreamType::TradeStream ? tradeMessage(i) : depthMessage(i, cid);
                assert(srb.putNowait(msg, ts, cid));
            }
            srb.close();
        }
    }
    QueueFeeder feeder(queuePool, srbPool, cfg.sCfg);
    feeder.run();
    for (auto &[key, queue] : queuePool.qLookup) {
        std::visit(
            [&](auto &q) {
                assert(q.didWsSwitch.load() && q.acceptedCid && q.qsize() == count);
                const std::size_t switchAt = key.second == StreamType::TradeStream ? 1 : 2;
                for (std::size_t i = 0; i < count; ++i) {
                    const bool cid = i >= switchAt;
                    const auto msg = key.second == StreamType::TradeStream ? tradeMessage(i) : depthMessage(i, cid);
                    const auto offset = order == 0 ? static_cast<unsigned>(cid)
                        : order == 1               ? 0U
                                                   : static_cast<unsigned>(!cid);
                    const auto ts = order == 1 ? 1000000 : 1000000 + i * 2000 + offset;
                    const auto roundedTs = key.first == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
                    assert(q.getNowait() == withReceiveTimestamp(msg, roundedTs));
                }
                assert(q.empty());
            },
            queue
        );
    }
    for (auto &[key, srb] : srbPool.srbs)
        assert(srb.empty());
}

void checkSingleRing(bool cid) {
    auto cfg = makeCfg();
    cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
    QueuePool queuePool(cfg);
    SrbPool srbPool(cfg);
    auto &q = std::get<TradeQueue>(*queuePool.getQueue(Market::Spot, StreamType::TradeStream));
    q.acceptedCid = cid;
    q.notAcceptedCid = !cid;
    auto &srb = srbPool.getSrb(Market::Spot, StreamType::TradeStream, cid);
    assert(srb.putNowait(tradeMessage(0), 3000, cid));
    assert(srb.putNowait(tradeMessage(1), 1000, cid));
    for (auto &[key, ring] : srbPool.srbs)
        ring.close();
    QueueFeeder feeder(queuePool, srbPool, cfg.sCfg);
    feeder.run();
    assert(q.getNowait() == withReceiveTimestamp(tradeMessage(0), 3));
    assert(q.getNowait() == withReceiveTimestamp(tradeMessage(1), 1));
    assert(q.empty());
}

void checkSubUnitOrdering() {
    auto cfg = makeCfg();
    cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
    QueuePool queuePool(cfg);
    SrbPool srbPool(cfg);
    auto &q = std::get<TradeQueue>(*queuePool.getQueue(Market::Spot, StreamType::TradeStream));
    q.setSwitchingWsMode();
    for (bool cid : {false, true}) {
        auto &srb = srbPool.getSrb(Market::Spot, StreamType::TradeStream, cid);
        assert(srb.putNowait(tradeMessage(0), cid ? 1000001 : 1000003, cid));
        assert(srb.putNowait(tradeMessage(1), cid ? 1000002 : 1000004, cid));
        srb.close();
    }
    QueueFeeder feeder(queuePool, srbPool, cfg.sCfg);
    feeder.run();
    assert(!q.didWsSwitch.load() && !q.acceptedCid && q.qsize() == 2);
    assert(q.getNowait() == withReceiveTimestamp(tradeMessage(0), 1000));
    assert(q.getNowait() == withReceiveTimestamp(tradeMessage(1), 1000));
}

void checkConcurrentDrain() {
    auto cfg = makeCfg();
    cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
    cfg.sCfg.srbCapacityBytes = 1024;
    QueuePool queuePool(cfg);
    SrbPool srbPool(cfg);
    auto &q = std::get<TradeQueue>(*queuePool.getQueue(Market::Spot, StreamType::TradeStream));
    QueueFeeder feeder(queuePool, srbPool, cfg.sCfg);
    std::thread consumer([&] {
        feeder.run();
    });
    std::array<std::thread, 2> producers;
    constexpr std::size_t count = 20000;
    for (std::size_t cid = 0; cid < producers.size(); ++cid) {
        producers[cid] = std::thread([&, cid] {
            auto &srb = srbPool.getSrb(Market::Spot, StreamType::TradeStream, cid != 0);
            for (std::size_t i = 0; i < count; ++i) {
                const auto msg = tradeMessage(i);
                while (!srb.putNowait(msg, i * 1000, cid != 0))
                    std::this_thread::yield();
            }
        });
    }
    for (auto &producer : producers)
        producer.join();
    for (auto &[key, srb] : srbPool.srbs)
        srb.close();
    consumer.join();
    assert(q.qsize() == count);
    for (std::size_t i = 0; i < count; ++i)
        assert(q.getNowait() == withReceiveTimestamp(tradeMessage(i), i));
    for (auto &[key, srb] : srbPool.srbs)
        assert(srb.empty());
}

int main() {
    for (int order = 0; order < 3; ++order)
        checkMerge(order);
    checkSingleRing(false);
    checkSingleRing(true);
    checkSubUnitOrdering();
    checkConcurrentDrain();
    std::cout << "Dual-ring merge, ties, FIFO, TQ/DQ cutover and concurrent shutdown checks passed\n";
}
