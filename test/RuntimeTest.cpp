#include "core/SRB.hpp"
#include "data_sink/DataSinkFacade.hpp"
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
#ifdef _WIN32
#include <crtdbg.h>
#endif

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
        return "{\"instruments\":{\"spot\":[\"btcusdt\"]},\"savePath\":" + jsonQuote((dir / "output").string()) + ',' +
            std::string(fields) + '}';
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
    writeFile(
        configPath,
        config(
            "\"saveTarget\":\"backblaze\",\"envFile\":" + jsonQuote(envPath.string()) +
            ",\"blobConnParams\":{\"backblazeBucketName\":\"explicit-bucket\",\"backblazeEndpointUrl\":\"https://s3.us-east-005.backblazeb2.com\"}"
        )
    );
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
    for (const auto invalid :
         {"BACKBLAZE_SECRET_ACCESS_KEY=\"fixture-secret",
          "BACKBLAZE_SECRET_ACCESS_KEY='fixture-secret' invalid",
          "fixture-secret-without-assignment",
          "1INVALID=fixture-secret"}) {
        writeFile(envPath, invalid);
        expectRejected();
    }
    writeFile(envPath, credentials + "BACKBLAZE_SECRET_ACCESS_KEY=\n");
    expectRejected();
    std::filesystem::remove(envPath);
    expectRejected();
    writeFile(configPath, config("\"saveTarget\":\"listen_only_for_test_purposes\""));
    expectRejected();
    writeFile(configPath, config("\"saveTarget\":\"json\""));
    cfg = DataSinkCfg::fromFile(configPath.string());
    assert(cfg.saveTarget == SaveTargetEnum::Json && !cfg.blobConnParams);
    assert(cfg.runtimeCfg.srbCapacityBytes == 16 * 1024 * 1024);
    for (const auto key : {"slabCount", "slabBytes", "largeSlabCount", "batchSize", "drainBytes"}) {
        writeFile(configPath, config("\"runtime\":{" + jsonQuote(key) + ":1}"));
        expectRejected();
    }
    for (const auto capacity : {0, 3, 4194304}) {
        writeFile(configPath, config("\"runtime\":{\"srbCapacityBytes\":" + std::to_string(capacity) + "}"));
        expectRejected();
    }
    writeFile(configPath, config("\"runtime\":{\"srbCapacityBytes\":128,\"maxMessageBytes\":32}"));
    cfg = DataSinkCfg::fromFile(configPath.string());
    assert(cfg.runtimeCfg.srbCapacityBytes == 128 && cfg.runtimeCfg.maxMsgBytes == 32);
    assert(cfg.prettyPrint().find("srbCapacityBytes=128") != std::string::npos);
    assert(cfg.prettyPrint().find("slabCount") == std::string::npos);
    std::filesystem::remove_all(dir);
}

void checkRing();
void checkPutAllocations();
void checkConcurrentChannel(bool pin = false);
void benchmarkClient();
void checkCollector();

int main(int argc, char **argv) {
#ifdef _WIN32
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _set_error_mode(_OUT_TO_STDERR);
#ifdef _DEBUG
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
#endif
    try {
        if (argc == 5 && std::string_view(argv[1]) == "--config" && std::string_view(argv[3]) == "--run-for") {
            auto cfg = DataSinkCfg::fromFile(argv[2]);
            BinanceDataSink sink(cfg);
            sink.run();
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(std::stoi(argv[4]));
            while (sink.isRunning() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            sink.stop();
            std::cout << sink.status() << '\n';
            return 0;
        }
        if (argc >= 3 &&
            (std::string_view(argv[1]) == "--archive-backblaze" ||
             std::string_view(argv[1]) == "--snapshot-backblaze" || std::string_view(argv[1]) == "--send-zipped" ||
             std::string_view(argv[1]) == "--emergency")) {
            auto cfg = DataSinkCfg::fromFile(argv[2]);
            auto dir = std::filesystem::path(cfg.savePath) / "spool";
            std::atomic<bool> stopFlag{false};
            EmergencySender sender(cfg, stopFlag, cfg.runtimeCfg.retryIntervalSeconds);
            if (std::string_view(argv[1]) == "--archive-backblaze") {
                const bool rotate = argc == 4 && std::string_view(argv[3]) == "rotate";
                if (rotate)
                    cfg.time.fileDurationSeconds = 1;
                ArchiveSegmentStore store(cfg);
                const auto ts = roundEpochNsToUs(1700000000123456789);
                for (auto pair : {"btcusdt", "ethusdt"}) {
                    for (int i = 0; i < 5; ++i) {
                        const auto payload = "{\"value\":" + std::to_string(i) + "} \n";
                        store.append(
                            Market::Spot,
                            StreamType::TradeStream,
                            pair,
                            withReceiveTimestamp(payload, ts),
                            payload.size() + 32
                        );
                    }
                }
                if (rotate) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
                    store.rotate();
                    for (auto pair : {"btcusdt", "ethusdt"})
                        store.append(
                            Market::Spot,
                            StreamType::TradeStream,
                            pair,
                            withReceiveTimestamp("{\"value\":5}", ts),
                            std::string_view("{\"value\":5}").size() + 32
                        );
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
            cfg.runtimeCfg.retryDelaySeconds = 0;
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
        if (argc == 2 && std::string_view(argv[1]) == "--benchmark-client") {
            benchmarkClient();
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
        checkPutAllocations();
        checkCollector();
        checkConcurrentChannel();
        WebSocket::validateUpgrade(
            "HTTP/1.1 101 Switching Protocols\r\nConnection: keep-alive, Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: abc\r\n\r\n",
            "abc"
        );
        bool rejected = false;
        try {
            WebSocket::validateUpgrade(
                "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: wrong\r\n\r\n",
                "abc"
            );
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
