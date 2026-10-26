#include "core/SharedRingBuffer.hpp"
#include "core/WebSocket.hpp"
#include "core/DataWriter.hpp"
#include "core/EmergencySender.hpp"
#include "core/ArchiveSegmentStore.hpp"
#include "core/SnapshotSrv.hpp"
#include "utils/Runtime.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

void checkEnvFile() {
    const auto dir = std::filesystem::temp_directory_path() / ("BinanceEnvFileTest-" + std::to_string(epochNs()));
    std::filesystem::create_directories(dir);
    const auto configPath = dir / "Config.json";
    const auto envPath = dir / "Credentials.env";
    const auto writeFile = [](const std::filesystem::path &path, std::string_view text) {
        std::ofstream file(path, std::ios::binary);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file << text;
    };
    const auto config = [&](std::string_view fields) {
        return "{\"instruments\":{\"spot\":[\"btcusdt\"]},\"savePath\":" + jsonQuote((dir / "output").string()) + ',' + std::string(fields) + '}';
    };
    const auto environmentValue = [] {
        const auto value = std::getenv("BACKBLAZE_ACCESS_KEY_ID");
        return value ? std::optional<std::string>(value) : std::nullopt;
    };
    const auto originalEnvironment = environmentValue();
    const std::string credentials = "\xEF\xBB\xBF# fixture\r\n\r\n"
                                    "export BACKBLAZE_ACCESS_KEY_ID = 'fixture-key' # comment\r\n"
                                    "BACKBLAZE_SECRET_ACCESS_KEY=\"fixture=secret#literal\"\r\n"
                                    "BACKBLAZE_ENDPOINT_URL=s3.us-west-004.backblazeb2.com # comment\r\n"
                                    "BACKBLAZE_BUCKET_NAME=old-bucket\r\n"
                                    "BACKBLAZE_BUCKET_NAME=fixture-bucket\r\n"
                                    "UNRELATED=value\r\n";
    writeFile(envPath, credentials);
    writeFile(configPath, config("\"saveTarget\":\"backblaze\",\"envFile\":\"Credentials.env\""));
    auto cfg = DataSinkCfg::fromFile(configPath.string());
    assert(cfg.blobConnParams->backblazeAccessKeyId == "fixture-key");
    assert(cfg.blobConnParams->backblazeSecretAccessKey == "fixture=secret#literal");
    assert(cfg.blobConnParams->backblazeBucketName == "fixture-bucket");
    assert(cfg.blobConnParams->backblazeEndpointUrl == "https://s3.us-west-004.backblazeb2.com");
    S3Client client(*cfg.blobConnParams);
    assert(environmentValue() == originalEnvironment);
    assert(cfg.prettyPrint().find("fixture") == std::string::npos);
    cfg.validate();
    assert(cfg.blobConnParams->backblazeEndpointUrl == "https://s3.us-west-004.backblazeb2.com");
    writeFile(configPath, config("\"saveTarget\":\"backblaze\",\"envFile\":" + jsonQuote(envPath.string()) + ",\"blobConnParams\":{\"backblazeBucketName\":\"explicit-bucket\",\"backblazeEndpointUrl\":\"https://s3.us-east-005.backblazeb2.com\"}"));
    cfg = DataSinkCfg::fromFile(configPath.string());
    assert(cfg.blobConnParams->backblazeAccessKeyId == "fixture-key");
    assert(cfg.blobConnParams->backblazeBucketName == "explicit-bucket");
    assert(cfg.blobConnParams->backblazeEndpointUrl == "https://s3.us-east-005.backblazeb2.com");
    const auto expectRejected = [&] {
        bool rejected = false;
        try {
            DataSinkCfg::fromFile(configPath.string());
        } catch (const std::exception &error) {
            rejected = true;
            assert(std::string_view(error.what()).find("fixture") == std::string_view::npos);
        }
        assert(rejected);
    };
    for (const auto invalid : {"BACKBLAZE_SECRET_ACCESS_KEY=\"fixture-secret", "BACKBLAZE_SECRET_ACCESS_KEY='fixture-secret' invalid", "fixture-secret-without-assignment", "1INVALID=fixture-secret"}) {
        writeFile(envPath, invalid);
        expectRejected();
    }
    writeFile(envPath, credentials + "BACKBLAZE_SECRET_ACCESS_KEY=\n");
    expectRejected();
    std::filesystem::remove(envPath);
    expectRejected();
    writeFile(configPath, config("\"saveTarget\":\"json\""));
    cfg = DataSinkCfg::fromFile(configPath.string());
    assert(cfg.saveTarget == SaveTargetEnum::Json && !cfg.blobConnParams);
    std::filesystem::remove_all(dir);
}

void checkRing() {
    SpscRingBuffer<std::uint64_t> ring(4);
    std::uint64_t value = 0;
    assert(!ring.getNowait(value));
    for (std::uint64_t i = 0; i < 4; ++i)
        assert(ring.putNowait(i));
    assert(!ring.putNowait(9));
    for (std::uint64_t i = 0; i < 4; ++i) {
        assert(ring.getNowait(value));
        assert(value == i);
    }
    for (std::uint64_t i = 0; i < 10000; ++i) {
        assert(ring.putNowait(i));
        assert(ring.getNowait(value));
        assert(value == i);
    }
}

void checkSlabs() {
    RuntimeCfg cfg;
    cfg.slabCount = 2;
    cfg.largeSlabCount = 2;
    cfg.slabBytes = 4096;
    cfg.maxMessageBytes = 8192;
    cfg.batchSize = 2;
    SharedRingBuffer srb(cfg);
    const std::string original(6000, 'x');
    assert(srb.putNowait(original, 7, false, 1));
    assert(srb.flush());
    BatchRef first;
    assert(srb.getNowait(first));
    assert(srb.putNowait(original, 8, true, 2));
    assert(srb.flush());
    assert(!srb.putNowait(original, 9, false, 3));
    const auto &msg = srb.getSlab(first.slabId).messages[0];
    assert(srb.view(msg) == original && msg.rxEpochNs == 7 && msg.connectionGeneration == 1);
    srb.reclaim(first.slabId);
    assert(srb.putNowait(original, 9, false, 3));
    srb.close();
    BatchRef batch;
    assert(srb.getNowait(batch));
    assert(srb.getSlab(batch.slabId).messages[0].rxEpochNs == 8);
    srb.reclaim(batch.slabId);
    assert(srb.getNowait(batch));
    assert(srb.getSlab(batch.slabId).messages[0].rxEpochNs == 9);
    srb.reclaim(batch.slabId);
    assert(srb.empty() && srb.producerDone.load());
}

void checkConcurrentChannel(
    bool pin = false
) {
    RuntimeCfg cfg;
    cfg.slabCount = 16;
    cfg.largeSlabCount = 2;
    cfg.slabBytes = 65536;
    cfg.maxMessageBytes = 65536;
    cfg.batchSize = 32;
    SharedRingBuffer srb(cfg);
    constexpr std::uint64_t count = 400000;
    std::atomic<bool> failed{false};
    std::vector<std::uint64_t> latencies;
    std::uint64_t payloadBytes = 0;
    auto begin = std::chrono::steady_clock::now();
    std::thread producer([&] {
        pinThread(1, pin);
        std::array<char, 1024> payload;
        for (std::uint64_t i = 0; i < count; ++i) {
            auto length = static_cast<std::size_t>(64 + i % 960);
            std::fill_n(payload.data(), length, static_cast<char>(i % 251));
            std::memcpy(payload.data(), &i, sizeof(i));
            auto ts = epochNs();
            while (!srb.putNowait({payload.data(), length}, ts, false, 1))
                std::this_thread::yield();
            if (i % 32 == 31)
                while (!srb.flush())
                    std::this_thread::yield();
        }
        srb.close();
    });
    std::thread consumer([&] {
        pinThread(2, pin);
        std::uint64_t expected = 0;
        for (;;) {
            BatchRef batch;
            if (!srb.getNowait(batch)) {
                if (srb.producerDone.load(std::memory_order_acquire) && srb.empty())
                    break;
                std::this_thread::yield();
                continue;
            }
            for (std::size_t j = 0; j < batch.count; ++j) {
                const auto &msg = srb.getSlab(batch.slabId).messages[j];
                auto payload = srb.view(msg);
                std::uint64_t actual = 0;
                std::memcpy(&actual, payload.data(), sizeof(actual));
                if (actual != expected || payload.size() != 64 + expected % 960)
                    failed = true;
                for (std::size_t k = sizeof(actual); k < payload.size(); ++k)
                    if (payload[k] != static_cast<char>(expected % 251))
                        failed = true;
                if (expected % 1024 == 0)
                    latencies.push_back(epochNs() - msg.rxEpochNs);
                payloadBytes += payload.size();
                ++expected;
            }
            srb.reclaim(batch.slabId);
            if (expected % 32768 == 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (expected != count)
            failed = true;
    });
    producer.join();
    consumer.join();
    assert(!failed);
    auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::ranges::sort(latencies);
    std::cout << "{\"scope\":\"SPSC_with_payload_copy_read_and_consumer_pauses\",\"pinned\":" << (pin ? "true" : "false") << ",\"records\":" << count << ",\"bytes\":" << payloadBytes << ",\"seconds\":" << seconds << ",\"msgPerSecond\":" << count / seconds << ",\"bytesPerSecond\":" << payloadBytes / seconds << ",\"p50Ns\":" << latencies[latencies.size() / 2] << ",\"p99Ns\":" << latencies[latencies.size() * 99 / 100] << "}\n";
}

int main(
    int argc,
    char **argv
) {
    try {
        if (argc >= 3 && (std::string_view(argv[1]) == "--archive-backblaze" || std::string_view(argv[1]) == "--snapshot-backblaze" || std::string_view(argv[1]) == "--send-zipped" || std::string_view(argv[1]) == "--emergency")) {
            auto cfg = DataSinkCfg::fromFile(argv[2]);
            auto dir = std::filesystem::path(cfg.savePath) / "spool";
            cfg.runtime.spoolBudget = std::make_shared<SpoolBudget>(dir, cfg.runtime.maxSpoolBytes);
            std::atomic<bool> stopFlag{false};
            if (std::string_view(argv[1]) == "--archive-backblaze") {
                const bool rotate = argc == 4 && std::string_view(argv[3]) == "rotate";
                if (rotate)
                    cfg.time.fileDurationSeconds = 1;
                ArchiveSegmentStore store(cfg);
                MsgRef msg{};
                msg.rxEpochNs = 1700000000123456789;
                msg.connectionGeneration = 7;
                for (auto pair : {"btcusdt", "ethusdt"}) {
                    for (int i = 0; i < 5; ++i) {
                        store.append(Market::Spot, StreamType::TradeStream, pair, msg, "{\"value\":" + std::to_string(i) + "} \n");
                    }
                }
                if (rotate) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
                    store.rotate();
                    for (auto pair : {"btcusdt", "ethusdt"})
                        store.append(Market::Spot, StreamType::TradeStream, pair, msg, "{\"value\":5}");
                    store.flush();
                } else if (argc == 3)
                    store.flush();
            } else if (std::string_view(argv[1]) == "--snapshot-backblaze") {
                SnapshotSrv snapshots(cfg, stopFlag);
                std::jthread stopper([&] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1600));
                    stopFlag.store(true, std::memory_order_release);
                });
                snapshots.run();
            } else if (std::string_view(argv[1]) == "--send-zipped" && argc == 4) {
                std::ifstream file(argv[3], std::ios::binary);
                file.exceptions(std::ios::badbit);
                if (!file)
                    throw std::runtime_error("Cannot open test input");
                std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
                DataWriter writer(cfg);
                writer.sendZippedJson(data, dir.string(), std::filesystem::path(argv[3]).stem().string());
            } else if (std::string_view(argv[1]) == "--emergency" && argc == 4) {
                EmergencySender sender(cfg, stopFlag, cfg.runtime.retryIntervalSeconds);
                std::jthread stopper([&] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(std::stoi(argv[3])));
                    stopFlag.store(true, std::memory_order_release);
                });
                sender.run();
            } else
                throw std::invalid_argument("Invalid archive test arguments");
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--check-config") {
            const auto cfg = DataSinkCfg::fromFile(argv[2]);
            if (cfg.saveTarget == SaveTargetEnum::Backblaze) {
                S3Client client(*cfg.blobConnParams);
            }
            std::cout << "Configuration validated without network requests\n";
            return 0;
        }
        if (argc == 4 && std::string_view(argv[1]) == "--flush-spool") {
            DataSinkCfg cfg;
            cfg.saveTarget = SaveTargetEnum::Backblaze;
            cfg.savePath = argv[2];
            cfg.runtime.retryDelaySeconds = 0;
            cfg.runtime.spoolBudget = std::make_shared<SpoolBudget>(std::filesystem::path(cfg.savePath) / "spool", cfg.runtime.maxSpoolBytes);
            cfg.blobConnParams.emplace();
            cfg.blobConnParams->backblazeAccessKeyId = "fixture-key";
            cfg.blobConnParams->backblazeSecretAccessKey = "fixture-secret";
            cfg.blobConnParams->backblazeBucketName = "fixture-bucket";
            cfg.blobConnParams->backblazeEndpointUrl = argv[3];
            std::atomic<bool> stopFlag{false};
            EmergencySender sender(cfg, stopFlag);
            sender.flushZipDirOnce();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--benchmark") {
            checkConcurrentChannel(true);
            return 0;
        }
        if (argc >= 3 && std::string_view(argv[1]) == "--websocket") {
            std::string caFile = argc >= 4 ? argv[3] : "";
            WebSocket ws(argv[2], 1024 * 1024, caFile, 3);
            int messages = 0;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!ws.isClosed() && std::chrono::steady_clock::now() < deadline) {
                ws.poll([&](std::string_view payload, std::uint64_t ts) {
                    if (payload != "hello fragmented world" && payload != std::string(70000, 'x'))
                        throw std::runtime_error("Unexpected WebSocket payload");
                    if (!ts)
                        throw std::runtime_error("Missing WebSocket timestamp");
                    ++messages;
                });
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (messages != 2 || !ws.isClosed())
                throw std::runtime_error("WebSocket did not complete");
            return 0;
        }
        if (argc == 4 && (std::string_view(argv[1]) == "--upload" || std::string_view(argv[1]) == "--upload-cancel")) {
            std::atomic<bool> stopFlag{false};
            std::jthread canceller;
            bool cancel = std::string_view(argv[1]) == "--upload-cancel";
            if (cancel)
                canceller = std::jthread([&] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    stopFlag.store(true);
                });
            BlobConnParams params;
            params.backblazeAccessKeyId = "fixture-key";
            params.backblazeSecretAccessKey = "fixture-secret";
            params.backblazeBucketName = "fixture-bucket";
            params.backblazeEndpointUrl = argv[3];
            S3Client client(params, {}, cancel ? &stopFlag : nullptr);
            client.uploadExistingFile(argv[2]);
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--writer") {
            DataSinkCfg cfg;
            DataWriter writer(cfg);
            writer.writeToJson("[{\"value\":1}]", argv[2], "sample");
            writer.writeToZip("[{\"value\":1}]", argv[2], "sample");
            bool rejected = false;
            try {
                writer.writeToJson("[]", argv[2], "sample");
            } catch (...) {
                rejected = true;
            }
            assert(rejected);
            assert(withReceiveTimestamp("{\"x\":1} \n", 42) == "{\"x\":1,\"_E\":42} \n");
            auto spool = std::filesystem::path(argv[2]) / "bounded";
            auto budget = std::make_shared<SpoolBudget>(spool, 5);
            ArchiveOutput first(spool, "first", false, budget);
            first.write("1234");
            first.finish();
            ArchiveOutput second(spool, "second", false, budget);
            rejected = false;
            try {
                second.write("12");
            } catch (...) {
                rejected = true;
            }
            assert(rejected && !std::filesystem::exists(spool / "second.json"));
            std::filesystem::remove(spool / "first.json");
            budget->release(4);
            second.write("12");
            second.finish();
            return 0;
        }
        checkEnvFile();
        checkRing();
        checkSlabs();
        checkConcurrentChannel();
        WebSocket::validateUpgrade("HTTP/1.1 101 Switching Protocols\r\nConnection: keep-alive, Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: abc\r\n\r\n", "abc");
        bool rejected = false;
        try {
            WebSocket::validateUpgrade("HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: wrong\r\n\r\n", "abc");
        } catch (...) {
            rejected = true;
        }
        assert(rejected);
        std::cout << "Runtime checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
