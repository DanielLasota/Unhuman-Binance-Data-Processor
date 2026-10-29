#include "core/DataCollector.hpp"
#include <simdjson.h>
#include <algorithm>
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
    cfg.runtime.pinThreads = false;
    cfg.runtime.maxMessageBytes = 2048;
    cfg.runtime.srbCapacityBytes = 65536;
    return cfg;
}

Channels makeChannels(
    const DataSinkCfg &cfg
) {
    Channels channels;
    for (auto market : cfg.instruments.getMarkets())
        for (auto streamType : {StreamType::TradeStream, StreamType::DifferenceDepthStream})
            channels[apChannelIdx(market, streamType)] = std::make_unique<SharedRingBuffer>(cfg.runtime.srbCapacityBytes, cfg.runtime.maxMessageBytes);
    return channels;
}

std::string payload(
    std::size_t lane,
    int id,
    int event = 1,
    std::string_view pair = {}
) {
    if (pair.empty())
        pair = lane % 3 == 2 ? "btcusd_perp" : "btcusdt";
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
    for (std::size_t i = 0; i < channels.size(); ++i) {
        auto &ring = *channels[i];
        const auto emit = [&](int id, bool cid, std::uint32_t generation, bool accept, int event = 1, std::string_view pair = {}) {
            const auto msg = payload(i, id, event, pair);
            const auto ns = 1700000000123456789ULL + received[i] * 1000000;
            assert(ring.putNowait(msg, ns, cid, generation));
            ++received[i];
            bytes[i] += msg.size();
            if (accept)
                expected[i].push_back(withReceiveTimestamp(msg, i % 3 == 0 ? roundEpochNsToUs(ns) : roundEpochNsToMs(ns)));
        };
        assert(ring.putControl(RecordKind::Reconnect, 1, false));
        emit(1, false, 1, true);
        emit(2, true, 1, false);
        assert(ring.putControl(RecordKind::BeginOverlap, 2, true));
        emit(3, false, 1, true, 10);
        emit(3, true, 2, false, 20);
        emit(4, true, 2, true);
        emit(5, false, 1, false);
        assert(ring.putControl(RecordKind::BeginOverlap, 3, false));
        assert(ring.putControl(RecordKind::CancelOverlap, 3, false));
        emit(6, true, 2, true);
        assert(ring.putNowait("{\"result\":null,\"id\":1}", 0, true, 2));
        assert(ring.putNowait("{\"code\":2}", 0, true, 2));
        assert(ring.putControl(RecordKind::Subscription, 2, true, "[\"ethusdt\"]"));
        assert(ring.putControl(RecordKind::Reconnect, 4, false));
        emit(7, true, 2, false);
        emit(8, false, 4, true, 1, "ethusdt");
        ring.close();
    }
    collector.run();
    failure.rethrow();
    std::uint64_t count = 0;
    for (std::size_t i = 0; i < channels.size(); ++i) {
        assert(actual[i] == expected[i]);
        assert(collector.received[i] == received[i] && collector.receivedBytes[i] == bytes[i]);
        const auto market = static_cast<Market>(i % 3 + 1);
        const auto type = i < 3 ? StreamType::TradeStream : StreamType::DifferenceDepthStream;
        assert(flags.getFlags(market, type).didWsSwitch == 2);
        assert(flags.getFlags(market, type).reconnectGeneration == 2);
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
    assert(channels[0]->putNowait(payload(0, 0), 1000000, false, 1));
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
            return channels[0]->putNowait(msg, 1000000 + i * 1000, false, 1);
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
        assert(channels[0]->putNowait(payload(0, 0), 1, false, 1));
    else {
        assert(channels[0]->putControl(RecordKind::BeginOverlap, 2, true));
        assert(channels[0]->putNowait("{\"event\":\"serverShutdown\"}", 1, true, 2));
    }
    collector.run();
    assert(failure.failed() && stop);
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
    assert(channels[0]->putNowait(payload(0, 7), 1700000000123456789, false, 1));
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
    checkIdleRotation();
}
