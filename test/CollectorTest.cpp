#include "core/DataCollector.hpp"
#include <simdjson.h>
#include <cassert>
#include <filesystem>
#include <fstream>


namespace {
DataSinkCfg collectorConfig() {
    DataSinkCfg cfg;
    cfg.instruments.spot = {"btcusdt"};
    cfg.instruments.usdMFutures = {"btcusdt"};
    cfg.instruments.coinMFutures = {"btcusd_perp"};
    cfg.saveTarget = SaveTargetEnum::Json;
    cfg.savePath = (std::filesystem::temp_directory_path() / ("CollectorTest-" + std::to_string(epochNs()))).string();
    cfg.runtimeCfg.pinThreads = false;
    cfg.runtimeCfg.maxMsgBytes = 2048;
    cfg.runtimeCfg.srbCapacityBytes = 65536;
    return cfg;
}

std::string payload(std::size_t lane, int id, int event = 1) {
    const auto pair = lane % 3 == 2 ? "btcusd_perp" : "btcusdt";
    const auto suffix = lane < 3 ? "@trade" : "@depth@100ms";
    return "{\"stream\":\"" + std::string(pair) + suffix + "\",\"lane\":" + std::to_string(lane) +
        ",\"data\":{\"E\":" + std::to_string(event) + ",\"s\":\"BTC\",\"t\":" + std::to_string(id) + "}} \n";
}

template <class Predicate> bool waitUntil(Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::yield();
    }
    return true;
}

void checkArchives(const DataSinkCfg &cfg, const std::array<std::vector<std::string>, 6> &expected) {
    std::array<bool, 6> found{};
    simdjson::dom::parser parser;
    for (const auto &entry : std::filesystem::directory_iterator(cfg.savePath)) {
        assert(entry.path().extension() == ".json");
        std::ifstream input(entry.path(), std::ios::binary);
        const std::string stored{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        const auto lane = parser.parse(stored).at(0)["lane"].get_uint64().value();
        assert(lane < found.size() && !found[lane]);
        found[lane] = true;
        std::string records = "[";
        for (const auto &msg : expected[lane]) {
            if (records.size() > 1)
                records += ',';
            records += msg;
        }
        assert(stored == records + ']');
    }
    for (std::size_t i = 0; i < found.size(); ++i)
        assert(found[i] == !expected[i].empty());
    std::filesystem::remove_all(cfg.savePath);
}

void checkSrbPool() {
    const auto cfg = collectorConfig();
    SrbPool srbPool(cfg.runtimeCfg);
    const std::array<SRB *, 6> expected{
        &srbPool.spotTradeSrb,
        &srbPool.usdMFuturesTradeSrb,
        &srbPool.coinMFuturesTradeSrb,
        &srbPool.spotDepthSrb,
        &srbPool.usdMFuturesDepthSrb,
        &srbPool.coinMFuturesDepthSrb
    };
    for (const auto market : {Market::Spot, Market::UsdMFutures, Market::CoinMFutures}) {
        for (const auto streamType : {StreamType::TradeStream, StreamType::DifferenceDepthStream}) {
            const auto i = apSrbIdx(market, streamType);
            auto &srb = srbPool.getSrb(market, streamType);
            assert(&srb == expected[i]);
            assert(srb.putNowait(payload(i, 1), 1000 + i, false));
            assert(srb.putNowait(payload(i, 2), 2000 + i, true));
            srb.close();
        }
    }
    for (std::size_t i = 0; i < expected.size(); ++i) {
        std::string msg;
        std::uint64_t ts;
        bool cid;
        assert(expected[i]->getNowait(msg, ts, cid));
        assert(msg == payload(i, 1) && ts == 1000 + i && !cid);
        assert(expected[i]->getNowait(msg, ts, cid));
        assert(msg == payload(i, 2) && ts == 2000 + i && cid);
        assert(!expected[i]->getNowait(msg, ts, cid) && expected[i]->producerDone);
    }
}

void checkQueuePool() {
    auto cfg = collectorConfig();
    cfg.instruments.usdMFutures.clear();
    cfg.instruments.coinMFutures.clear();
    for (int repeat = 0; repeat < 2; ++repeat) {
        QueuePoolDataSink queuePool(cfg);
        assert(queuePool.queueLookup.size() == 6);
        assert(!queuePool.getQueue(Market::Unknown, StreamType::TradeStream));
        assert(!queuePool.getQueue(Market::Spot, StreamType::DepthSnapshot));
        assert(
            std::get<DifferenceDepthQueue *>(*queuePool.getQueue(Market::Spot, StreamType::DifferenceDepthStream)) ==
            &queuePool.spotDepthQueue
        );
        assert(
            std::get<TradeQueue *>(*queuePool.getQueue(Market::Spot, StreamType::TradeStream)) ==
            &queuePool.spotTradeQueue
        );
        assert(
            std::get<DifferenceDepthQueue *>(
                *queuePool.getQueue(Market::UsdMFutures, StreamType::DifferenceDepthStream)
            ) == &queuePool.usdMFuturesDepthQueue
        );
        assert(
            std::get<TradeQueue *>(*queuePool.getQueue(Market::UsdMFutures, StreamType::TradeStream)) ==
            &queuePool.usdMFuturesTradeQueue
        );
        assert(
            std::get<DifferenceDepthQueue *>(
                *queuePool.getQueue(Market::CoinMFutures, StreamType::DifferenceDepthStream)
            ) == &queuePool.coinMFuturesDepthQueue
        );
        assert(
            std::get<TradeQueue *>(*queuePool.getQueue(Market::CoinMFutures, StreamType::TradeStream)) ==
            &queuePool.coinMTradeQueue
        );
        std::array<std::string, 6> messages;
        for (auto &[key, queue] : queuePool.queueLookup) {
            const auto [market, streamType] = key;
            const auto i = apSrbIdx(market, streamType);
            assert(queuePool.getQueue(market, streamType) == &queue);
            assert(std::holds_alternative<TradeQueue *>(queue) == (streamType == StreamType::TradeStream));
            messages[i] = payload(i, 100 + static_cast<int>(i));
            std::visit(
                [&](auto *queue) {
                    assert(queue->market() == market);
                    assert(queue->pairsAmount == (market == Market::Spot ? 1 : 0));
                    queue->put(messages[i], 1000 + i, true);
                    assert(queue->empty());
                    queue->put(messages[i], 1000 + i, false);
                },
                queue
            );
        }
        for (auto &[key, queue] : queuePool.queueLookup) {
            const auto i = apSrbIdx(key.first, key.second);
            std::visit(
                [&](auto *queue) {
                    assert(queue->qsize() == 1);
                    assert(queue->getNowait() == withReceiveTimestamp(messages[i], 1000 + i));
                    assert(queue->empty());
                },
                queue
            );
        }
    }
    assert(TradeQueue::getInstanceCount() == 0 && DifferenceDepthQueue::getInstanceCount() == 0);
}

void checkQueueSwitching() {
    auto check = [](auto &queue, std::size_t lane) {
        bool cid = false;
        for (int rotation = 0; rotation < 4; ++rotation) {
            queue.setSwitchingWsMode();
            const auto msg = payload(lane, rotation);
            queue.put(msg, 1000, cid);
            assert(!queue.didWsSwitch);
            assert(queue.getNowait() == withReceiveTimestamp(msg, 1000));
            queue.put(msg, 2000, !cid);
            assert(queue.didWsSwitch.exchange(false, std::memory_order_acq_rel));
            assert(queue.empty());
            cid = !cid;
            assert(queue.acceptedCid == cid && queue.notAcceptedCid == !cid);
            queue.put(msg, 3000, !cid);
            assert(queue.empty());
            queue.put(msg, 4000, cid);
            assert(queue.getNowait() == withReceiveTimestamp(msg, 4000));
            assert(!queue.didWsSwitch);
        }
    };
    TradeQueue tq(Market::Spot, 1);
    DifferenceDepthQueue ddq(Market::Spot, 1);
    check(tq, 0);
    check(ddq, 3);
}

void checkConcurrentQueueSwitching() {
    auto check = [](auto &queue, std::size_t lane) {
        std::atomic<bool> started{false}, done{false};
        std::thread task([&] {
            do {
                queue.setSwitchingWsMode();
                queue.setContinuousListeningMode();
                started.store(true, std::memory_order_release);
            } while (!done.load(std::memory_order_acquire));
        });
        assert(waitUntil([&] {
            return started.load(std::memory_order_acquire);
        }));
        for (int i = 0; i < 1000; ++i) {
            const auto msg = payload(lane, i);
            queue.put(msg, i, false);
            assert(queue.getNowait() == withReceiveTimestamp(msg, i));
            assert(queue.empty() && !queue.didWsSwitch);
        }
        done.store(true, std::memory_order_release);
        task.join();
        queue.setSwitchingWsMode();
        const auto msg = payload(lane, 1000);
        queue.put(msg, 1000, false);
        queue.put(msg, 2000, true);
        assert(queue.didWsSwitch.exchange(false, std::memory_order_acq_rel));
        assert(queue.acceptedCid && !queue.notAcceptedCid);
        assert(queue.getNowait() == withReceiveTimestamp(msg, 1000));
        assert(queue.empty());
    };
    TradeQueue tq(Market::Spot, 1);
    DifferenceDepthQueue ddq(Market::Spot, 1);
    check(tq, 0);
    check(ddq, 3);
}

void checkFiltering() {
    auto cfg = collectorConfig();
    SrbPool srbPool(cfg.runtimeCfg);
    auto &channels = srbPool.srbs;
    QueuePoolDataSink queuePool(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    std::array<std::vector<std::string>, 6> expected;
    std::array<std::uint64_t, 6> received{}, bytes{};
    DataCollector collector(cfg, queuePool, stop, srbPool, failure);
    std::thread task([&] {
        collector.run();
    });
    for (auto &[key, queue] : queuePool.queueLookup) {
        const auto i = apSrbIdx(key.first, key.second);
        auto &ring = *channels[i];
        auto &didWsSwitch = std::visit(
            [](auto *queue) -> std::atomic<bool> & {
                return queue->didWsSwitch;
            },
            queue
        );
        const auto emit = [&](int id, bool cid, bool accept, int event = 1) {
            const auto msg = payload(i, id, event);
            const auto ns = 1700000000123456789ULL + received[i] * 1000000;
            assert(ring.putNowait(msg, ns, cid));
            ++received[i];
            bytes[i] += msg.size();
            if (accept)
                expected[i].push_back(
                    withReceiveTimestamp(msg, i % 3 == 0 ? roundEpochNsToUs(ns) : roundEpochNsToMs(ns))
                );
        };
        emit(1, false, true);
        emit(2, false, true);
        emit(99, true, false);
        bool cid = false;
        for (int rotation = 0; rotation < 4; ++rotation) {
            std::visit(
                [](auto *queue) {
                    queue->setSwitchingWsMode();
                },
                queue
            );
            assert(!didWsSwitch.load(std::memory_order_acquire));
            emit(3 + rotation * 10, cid, true, 10);
            emit(3 + rotation * 10, !cid, false, 20);
            assert(waitUntil([&] {
                return didWsSwitch.exchange(false, std::memory_order_acq_rel);
            }));
            emit(4 + rotation * 10, !cid, true);
            emit(5 + rotation * 10, cid, false);
            cid = !cid;
            emit(6 + rotation * 10, cid, true);
            emit(7 + rotation * 10, !cid, false);
        }
        emit(50, cid, true);
        emit(51, cid, true);
        emit(52, !cid, false);
        emit(53, cid, true);
        emit(54, !cid, false);
        ring.close();
    }
    task.join();
    failure.rethrow();
    std::uint64_t count = 0;
    for (std::size_t i = 0; i < channels.size(); ++i) {
        assert(collector.received[i] == received[i] && collector.receivedBytes[i] == bytes[i]);
        count += expected[i].size();
        assert(channels[i]->empty());
    }
    for (auto &[key, queue] : queuePool.queueLookup)
        std::visit(
            [](auto *queue) {
                assert(!queue->didWsSwitch);
            },
            queue
        );
    assert(collector.accepted == count && !stop);
    checkArchives(cfg, expected);
}

void checkCollectorBacklog() {
    auto cfg = collectorConfig();
    cfg.instruments.usdMFutures.clear();
    cfg.instruments.coinMFutures.clear();
    SrbPool srbPool(cfg.runtimeCfg);
    auto &channels = srbPool.srbs;
    QueuePoolDataSink queuePool(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    std::array<std::vector<std::string>, 6> expected;
    DataCollector collector(cfg, queuePool, stop, srbPool, failure);
    std::thread task([&] {
        collector.run();
    });
    bool published = true;
    for (int i = 0; i < 2000 && published; ++i) {
        const auto msg = payload(0, i);
        published = waitUntil([&] {
            return channels[0]->putNowait(msg, 1000000 + i * 1000, false);
        });
        if (published)
            expected[0].push_back(withReceiveTimestamp(msg, 1000 + i));
    }
    srbPool.spotTradeSrb.close();
    srbPool.spotDepthSrb.close();
    task.join();
    failure.rethrow();
    assert(published && channels[0]->empty() && collector.accepted == expected[0].size());
    assert(!srbPool.usdMFuturesTradeSrb.producerDone && !srbPool.coinMFuturesTradeSrb.producerDone);
    checkArchives(cfg, expected);
}

void checkCollectorFailure(bool writer) {
    auto cfg = collectorConfig();
    cfg.instruments.usdMFutures.clear();
    cfg.instruments.coinMFutures.clear();
    SrbPool srbPool(cfg.runtimeCfg);
    auto &channels = srbPool.srbs;
    QueuePoolDataSink queuePool(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    if (writer) {
        std::ofstream file(cfg.savePath);
        file << "A file cannot be used as an archive directory";
        assert(file.good());
    }
    DataCollector collector(cfg, queuePool, stop, srbPool, failure);
    if (writer)
        assert(channels[0]->putNowait(payload(0, 0), 1, false));
    else
        assert(channels[0]->putNowait("{\"stream\":\"ethusdt@trade\",\"data\":{}}", 1, false));
    collector.run();
    assert(failure.failed() && stop);
    std::filesystem::remove_all(cfg.savePath);
}

void checkStopWithPendingRotation() {
    auto cfg = collectorConfig();
    SrbPool srbPool(cfg.runtimeCfg);
    auto &channels = srbPool.srbs;
    QueuePoolDataSink queuePool(cfg);
    FailureState failure;
    std::atomic<bool> stop{true};
    auto &queue = queuePool.spotTradeQueue;
    queue.setSwitchingWsMode();
    assert(channels[0]->putNowait(payload(0, 9), 1000000, false));
    assert(channels[0]->putNowait(payload(0, 9), 1000000, true));
    assert(channels[0]->putNowait(payload(0, 10), 2000000, true));
    assert(channels[0]->putNowait(payload(0, 10), 2000000, false));
    for (auto &channel : channels)
        channel->close();
    DataCollector collector(cfg, queuePool, stop, srbPool, failure);
    collector.run();
    failure.rethrow();
    std::array<std::vector<std::string>, 6> expected;
    expected[0] = {withReceiveTimestamp(payload(0, 9), 1000), withReceiveTimestamp(payload(0, 10), 2000)};
    checkArchives(cfg, expected);
    assert(queue.didWsSwitch);
    for (const auto &channel : channels)
        assert(channel->producerDone && channel->empty());
}

void checkIdleRotation() {
    auto cfg = collectorConfig();
    cfg.instruments.usdMFutures.clear();
    cfg.instruments.coinMFutures.clear();
    cfg.time.fileDurationSeconds = 1;
    cfg.saveTarget = SaveTargetEnum::Json;
    auto directory = std::filesystem::temp_directory_path() / ("CollectorTest-" + std::to_string(epochNs()));
    cfg.savePath = directory.string();
    SrbPool srbPool(cfg.runtimeCfg);
    auto &channels = srbPool.srbs;
    QueuePoolDataSink queuePool(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    DataCollector collector(cfg, queuePool, stop, srbPool, failure);
    assert(channels[0]->putNowait(payload(0, 7), 1700000000123456789, false));
    std::thread task([&] {
        collector.run();
    });
    std::filesystem::path archive;
    bool rotated = waitUntil([&] {
        if (std::filesystem::exists(directory))
            for (const auto &entry : std::filesystem::directory_iterator(directory))
                if (entry.path().extension() == ".json") {
                    archive = entry.path();
                    return true;
                }
        return false;
    });
    for (auto &channel : channels)
        if (channel)
            channel->close();
    task.join();
    failure.rethrow();
    assert(rotated);
    std::ifstream input(archive, std::ios::binary);
    const std::string stored{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    assert(stored == "[" + withReceiveTimestamp(payload(0, 7), 1700000000123457) + "]");
    input.close();
    std::filesystem::remove_all(directory);
}
}

void checkCollector() {
    checkSrbPool();
    checkQueuePool();
    checkQueueSwitching();
    checkConcurrentQueueSwitching();
    checkFiltering();
    checkCollectorBacklog();
    checkCollectorFailure(true);
    checkCollectorFailure(false);
    checkStopWithPendingRotation();
    checkIdleRotation();
}
