#include "core/DataCollector.hpp"
#include "core/StreamSrv.hpp"
#include <simdjson.h>
#include <cassert>
#include <condition_variable>
#include <filesystem>
#include <fstream>

namespace {
DataSinkCfg collectorConfig() {
    DataSinkCfg cfg;
    cfg.instruments.spot = {"btcusdt"};
    cfg.instruments.usdMFutures = {"btcusdt"};
    cfg.instruments.coinMFutures = {"btcusd_perp"};
    cfg.saveTarget = SaveTargetEnum::ListenOnlyForTestPurposes;
    cfg.runtimeCfg.pinThreads = false;
    cfg.runtimeCfg.maxMessageBytes = 2048;
    cfg.runtimeCfg.srbCapacityBytes = 65536;
    return cfg;
}

Srbs makeChannels(
    const DataSinkCfg &cfg
) {
    Srbs srbs;
    for (const auto m : cfg.instruments.getMarkets())
        for (const auto st : {StreamType::TradeStream, StreamType::DifferenceDepthStream})
            srbs[apSrbIdx(m, st)] = std::make_unique<SharedRingBuffer>(cfg.runtimeCfg.srbCapacityBytes, cfg.runtimeCfg.maxMessageBytes);
    return srbs;
}

std::string payload(
    std::size_t lane,
    int id,
    int event = 1
) {
    const auto pair = lane % 3 == 2 ? "btcusd_perp" : "btcusdt";
    const auto suffix = lane < 3 ? "@trade" : "@depth@100ms";
    return "{\"stream\":\"" + std::string(pair) + suffix + "\",\"lane\":" + std::to_string(lane) + ",\"data\":{\"E\":" + std::to_string(event) + ",\"s\":\"BTC\",\"t\":" + std::to_string(id) + "}} \n";
}

template <class Predicate>
bool waitUntil(
    Predicate predicate
) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::yield();
    }
    return true;
}

void checkFiltering() {
    auto cfg = collectorConfig();
    auto channels = makeChannels(cfg);
    QueueFlagsPool flags(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    std::array<std::vector<std::string>, 6> expected, actual;
    std::array<std::uint64_t, 6> received{}, bytes{};
    simdjson::dom::parser parser;
    DataCollector collector(cfg, flags, stop, channels, failure, [&](std::string_view msg) {
        auto document = parser.parse(msg.data(), msg.size()).value();
        auto lane = document["lane"].get_uint64().value();
        actual.at(lane).emplace_back(msg);
    });
    std::thread task([&] {
        collector.run();
    });
    for (std::size_t i = 0; i < channels.size(); ++i) {
        auto &ring = *channels[i];
        const auto market = static_cast<Market>(i % 3 + 1);
        const auto type = i < 3 ? StreamType::TradeStream : StreamType::DifferenceDepthStream;
        auto &qFlags = flags.getFlags(market, type);
        const auto request = [&](std::atomic<bool> &flag) {
            flag.store(true, std::memory_order_release);
            assert(waitUntil([&] {
                return !flag.load(std::memory_order_acquire);
            }));
        };
        const auto emit = [&](int id, bool cid, bool accept, int event = 1) {
            const auto msg = payload(i, id, event);
            const auto ns = 1700000000123456789ULL + received[i] * 1000000;
            assert(ring.putNowait(msg, ns, cid));
            ++received[i];
            bytes[i] += msg.size();
            if (accept)
                expected[i].push_back(withReceiveTimestamp(msg, i % 3 == 0 ? roundEpochNsToUs(ns) : roundEpochNsToMs(ns)));
        };
        request(qFlags.reset);
        emit(1, false, true);
        emit(1, false, true);
        emit(2, true, false);
        bool cid = false;
        for (int rotation = 0; rotation < 4; ++rotation) {
            request(qFlags.setSwitchingWsMode);
            assert(!qFlags.didWsSwitch.load(std::memory_order_acquire));
            assert(!qFlags.reconnect.load(std::memory_order_acquire));
            emit(3 + rotation * 10, cid, true, 10);
            emit(3 + rotation * 10, !cid, false, 20);
            assert(waitUntil([&] {
                return qFlags.didWsSwitch.load(std::memory_order_acquire);
            }));
            emit(4 + rotation * 10, !cid, true);
            emit(5 + rotation * 10, cid, false);
            assert(ring.putNowait("{\"event\":\"serverShutdown\"}", 0, cid));
            cid = !cid;
            assert(ring.putNowait("{\"event\":\"serverShutdown\"}", 0, cid));
            request(qFlags.reset);
            assert(!qFlags.reconnect && !qFlags.didWsSwitch);
            emit(6 + rotation * 10, cid, true);
            emit(7 + rotation * 10, !cid, false);
        }
        assert(ring.putNowait("{\"result\":null,\"id\":1}", 0, cid));
        assert(ring.putNowait("{\"code\":2}", 0, cid));
        assert(waitUntil([&] {
            return qFlags.reconnect.load(std::memory_order_acquire);
        }));
        emit(50, cid, true);
        assert(ring.putNowait("{\"event\":\"serverShutdown\"}", 0, cid));
        request(qFlags.reset);
        assert(!qFlags.reconnect && !qFlags.didWsSwitch);
        emit(51, cid, true);
        emit(52, !cid, false);
        request(qFlags.reset);
        emit(53, cid, true);
        emit(54, !cid, false);
        ring.close();
    }
    task.join();
    failure.rethrow();
    std::uint64_t count = 0;
    for (std::size_t i = 0; i < channels.size(); ++i) {
        assert(actual[i] == expected[i]);
        assert(collector.received[i] == received[i] && collector.receivedBytes[i] == bytes[i]);
        const auto market = static_cast<Market>(i % 3 + 1);
        const auto type = i < 3 ? StreamType::TradeStream : StreamType::DifferenceDepthStream;
        assert(!flags.getFlags(market, type).didWsSwitch);
        assert(!flags.getFlags(market, type).reconnect);
        count += expected[i].size();
        assert(channels[i]->empty());
    }
    assert(collector.accepted == count && !stop);
}

void checkSlowWriter() {
    auto cfg = collectorConfig();
    cfg.instruments.usdMFutures.clear();
    cfg.instruments.coinMFutures.clear();
    auto channels = makeChannels(cfg);
    QueueFlagsPool flags(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    std::mutex mutex;
    std::condition_variable ready;
    bool entered = false, release = false;
    std::vector<std::string> expected, actual;
    DataCollector collector(cfg, flags, stop, channels, failure, [&](std::string_view msg) {
        std::unique_lock lock(mutex);
        entered = true;
        ready.notify_one();
        ready.wait(lock, [&] {
            return release;
        });
        actual.emplace_back(msg);
    });
    std::thread task([&] {
        collector.run();
    });
    assert(channels[0]->putNowait(payload(0, 0), 1000000, false));
    expected.push_back(withReceiveTimestamp(payload(0, 0), 1000));
    bool began;
    {
        std::unique_lock lock(mutex);
        began = ready.wait_for(lock, std::chrono::seconds(5), [&] {
            return entered;
        });
    }
    bool published = true;
    for (int i = 1; i < 2000 && published; ++i) {
        const auto msg = payload(0, i);
        published = waitUntil([&] {
            return channels[0]->putNowait(msg, 1000000 + i * 1000, false);
        });
        if (published)
            expected.push_back(withReceiveTimestamp(msg, 1000 + i));
    }
    bool drained = waitUntil([&] {
        return collector.accepted == expected.size() && channels[0]->empty();
    });
    for (auto &channel : channels)
        if (channel)
            channel->close();
    {
        const std::lock_guard lock(mutex);
        release = true;
    }
    ready.notify_one();
    task.join();
    failure.rethrow();
    assert(began && published && drained && actual == expected);
}

void checkCollectorFailure(
    bool writer
) {
    auto cfg = collectorConfig();
    cfg.instruments.usdMFutures.clear();
    cfg.instruments.coinMFutures.clear();
    auto channels = makeChannels(cfg);
    QueueFlagsPool flags(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    DataCollector collector(cfg, flags, stop, channels, failure, [&](std::string_view) {
        if (writer)
            throw std::runtime_error("Fixture writer failure");
    });
    if (writer)
        assert(channels[0]->putNowait(payload(0, 0), 1, false));
    else {
        auto &request = flags.getFlags(Market::Spot, StreamType::TradeStream).setSwitchingWsMode;
        request.store(true, std::memory_order_release);
        std::thread task([&] {
            collector.run();
        });
        assert(waitUntil([&] {
            return !request.load(std::memory_order_acquire);
        }));
        assert(channels[0]->putNowait("{\"event\":\"serverShutdown\"}", 1, true));
        task.join();
        assert(failure.failed() && stop);
        return;
    }
    collector.run();
    assert(failure.failed() && stop);
}

void checkStopWhileWaiting() {
    auto cfg = collectorConfig();
    auto channels = makeChannels(cfg);
    QueueFlagsPool flags(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    assert(channels[0]->putNowait(payload(0, 9), 1000000, false));
    StreamService service(cfg, flags, stop, channels, failure);
    std::thread task([&] {
        service.run();
    });
    assert(waitUntil([&] {
        return flags.getFlags(Market::Spot, StreamType::TradeStream).reset.load(std::memory_order_acquire);
    }));
    stop.store(true, std::memory_order_release);
    task.join();
    failure.rethrow();
    std::vector<std::string> actual;
    DataCollector collector(cfg, flags, stop, channels, failure, [&](std::string_view msg) {
        actual.emplace_back(msg);
    });
    collector.run();
    failure.rethrow();
    assert(actual == std::vector<std::string>{withReceiveTimestamp(payload(0, 9), 1000)});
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
    auto channels = makeChannels(cfg);
    QueueFlagsPool flags(cfg);
    FailureState failure;
    std::atomic<bool> stop{false};
    DataCollector collector(cfg, flags, stop, channels, failure);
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
    checkFiltering();
    checkSlowWriter();
    checkCollectorFailure(true);
    checkCollectorFailure(false);
    checkStopWhileWaiting();
    checkIdleRotation();
}
