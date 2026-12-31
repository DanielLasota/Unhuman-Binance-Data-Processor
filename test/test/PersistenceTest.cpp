#include "test/test/IngressFixture.hpp"
#include "core/DataCollector.hpp"
#include "core/EmergencySender.hpp"
#include "core/QPool.hpp"
#include "core/SnapshotSrv.hpp"
#include "core/ZipWriter.hpp"


namespace {
std::string destination;
namespace fs = std::filesystem;
}

extern "C" CURLcode __real_curl_easy_perform(CURL *handle);

extern "C" CURLcode __wrap_curl_easy_perform(CURL *handle) {
    auto *rule = curl_slist_append(nullptr, destination.c_str());
    check(rule && curl_easy_setopt(handle, CURLOPT_CONNECT_TO, rule) == CURLE_OK, "HTTPS redirect");
    const auto result = __real_curl_easy_perform(handle);
    check(curl_easy_setopt(handle, CURLOPT_CONNECT_TO, nullptr) == CURLE_OK, "redirect release");
    curl_slist_free_all(rule);
    return result;
}

class PersistenceTest : public IngressFixture {
    private:
        DataSinkCfg config;
        std::atomic<bool> stop{};
        std::atomic<unsigned> finished{};

        void files() {
            const auto &path = config.sCfg.savePath;
            DataWriter writer(config);
            assert(writer.saveData("[1,2,3]", path, "local"));
            assert(!writer.saveData("[]", path, "local"));
            assert(!writer.saveData("[]", path, "../outside"));
            std::ofstream(fs::path(path) / "stale.json.part") << "keep";
            assert(!writer.saveData("[]", path, "stale"));
            assert(!writer.saveData("[]", (fs::path(path) / "local.json").string(), "nested"));
            auto compressed = config;
            compressed.saveTarget = SaveTargetEnum::Zip;
            DataWriter zip(compressed);
            assert(zip.saveData("[1,2,3]", path, "local"));
            assert(!zip.saveData("[]", path, "local"));
            ZipWriter failure("zip.json", [](auto) {
                return false;
            });
            assert(!failure.write("[]") && !failure.finish());
            ZipWriter oversized(std::string(65536, 'x'), [](auto) {
                return true;
            });
            assert(!oversized.write("[]") && !oversized.finish());
        }

        void finalDrain() {
            auto single = config;
            single.time.fileDurationSeconds = 1;
            single.instruments.usdMFutures.pairs.clear();
            single.instruments.spot.streamTypes = {StreamType::TradeStream};
            QPool queues(single);
            auto &trade = std::get<TradeQueue>(*queues.getQueue(Market::Spot, StreamType::TradeStream));
            std::atomic<bool> finish{};
            DataCollector collector(single, queues, finish);
            trade.put(R"({"stream":"btcusdt@trade","data":{"s":"BTCUSDT","t":101}})", 17, false);
            using Wall = std::chrono::system_clock;
            const auto start = std::chrono::floor<std::chrono::seconds>(Wall::now()) + 1s;
            std::this_thread::sleep_until(start + 20ms);
            std::jthread worker([&] {
                const auto result = collector.run();
                check(result.has_value(), result ? "" : result.error().c_str());
            });
            while (!queues.released.load(std::memory_order_acquire)) {
                check(Wall::now() < start + 1800ms, "first collection missed scheduling window");
                std::this_thread::sleep_for(2ms);
            }
            trade.put(R"({"stream":"btcusdt@trade","data":{"s":"BTCUSDT","t":102}})", 19, false);
            finish.store(true, std::memory_order_release);
            worker.join();
            assert(trade.empty());
        }

        void upload() {
            assert(pinThread(2));
            DataWriter primary(config);
            const auto spool = fs::path(config.sCfg.savePath) / "spool";
            assert(primary.saveData("[7]", spool, "success"));
            assert(!fs::exists(spool));
            assert(primary.saveData("[8]", spool, "retry"));
            assert(fs::exists(spool / "retry.zip"));
            EmergencySender recovery(config, stop, 1);
            assert(recovery.flushZipDirOnce());
            assert(fs::exists(spool / "retry.zip"));
            assert(recovery.flushZipDirOnce());
            assert(!fs::exists(spool / "retry.zip"));
            S3Client client(*config.blobConnParams, config.sCfg);
            const std::string bytes((8 << 20) + 76543, 'x');
            assert(client.uploadPayload(bytes, "multi.zip"));
            assert(!client.uploadPayload(bytes, "etag.zip"));
            assert(!client.uploadPayload(bytes, "commit.zip"));
            assert(!client.uploadExistingFile(spool / "not-found.zip"));
            auto single = config;
            single.instruments.usdMFutures.pairs.clear();
            single.instruments.spot.streamTypes = {StreamType::TradeStream};
            QPool queues(single);
            auto *trade = queues.getQueue(Market::Spot, StreamType::TradeStream);
            assert(trade);
            std::get<TradeQueue>(*trade).put(R"({"stream":"btcusdt@trade","data":{"s":"BTCUSDT","t":123}})", 42, false);
            std::atomic<bool> finalDrain{true};
            DataCollector collector(single, queues, finalDrain);
            assert(collector.run());
            assert(std::get<TradeQueue>(*trade).empty());
            finished.fetch_add(1, std::memory_order_release);
        }

        void snapshots() {
            assert(pinThread(3));
            auto local = config;
            local.saveTarget = SaveTargetEnum::Json;
            local.instruments.spot.pairs = {"ethusdt", "btcusdt"};
            QPool queues(local);
            SnapshotSrv service(local, stop, queues);
            auto &spot = queues.continuity.at(Market::Spot).at("btcusdt");
            using enum Continuity::Result;
            assert(spot.depth(Market::Spot, 1, 4, 0, true) == Continuous);
            assert(spot.depth(Market::Spot, 6, 7, 0, true) == Gap);
            assert(service.fetchAndSaveSnapshots(false));
            assert(spot.depth(Market::Spot, 8, 122, 0, true) == Continuous);
            assert(spot.depth(Market::Spot, 123, 124, 0, true) == Recovered);
            assert(!spot.beginSnapshot());
            SnapshotSrv throttled(local, stop, queues);
            auto &pending = queues.continuity.at(Market::Spot).at("ethusdt");
            assert(pending.depth(Market::Spot, 1, 4, 0, true) == Continuous);
            assert(pending.depth(Market::Spot, 6, 8, 0, true) == Gap);
            assert(throttled.fetchAndSaveSnapshots(true));
            assert(throttled.retryAfter > Clock::now() + 80s);
            assert(throttled.fetchAndSaveSnapshots(false));
            assert(throttled.fetchAndSaveSnapshots(true));
            assert(pending.beginSnapshot());
            std::uint64_t id{};
            assert(
                !service.requestSnapshotWithTimestamps({Market::Spot, StreamType::DepthSnapshot, {"solusdt"}, {}}, id)
            );
            local.instruments.spot.pairs.clear();
            SnapshotSrv periodic(local, stop, queues);
            assert(periodic.fetchAndSaveSnapshots(true));
            assert(!httpRequest("", "https://api.binance.com/", "GET"));
            assert(!httpRequest("127.0.0.2", "https://wrong.example.invalid/", "GET", {}, {}, wsCert));
            finished.fetch_add(1, std::memory_order_release);
        }

    public:
        void run(const std::string &dir) {
            config.sCfg = cfg;
            config.sCfg.savePath = dir;
            config.sCfg.nonDpdkNic.address = "127.0.0.2";
            config.sCfg.downstreamCpu = 2;
            config.instruments.spot.pairs = config.instruments.usdMFutures.pairs = {"btcusdt"};
            files();
            finalDrain();
            config.saveTarget = SaveTargetEnum::Backblaze;
            config.blobConnParams =
                BlobConnParams{"dummy", "fixture", "https://s3.us-west-001.backblazeb2.com", "test"};
            assert(initializeNetwork());
            start(Market::Spot, StreamType::TradeStream, false);
            std::jthread primary([&] {
                upload();
            });
            std::jthread rest([&] {
                snapshots();
            });
            const auto end = Clock::now() + 30s;
            unsigned sent{};
            while (finished.load(std::memory_order_acquire) < 2) {
                const std::string payload = std::to_string(++sent);
                send(frame(payload));
                expect(payload, lastStamp);
                check(Clock::now() < end, "HTTPS test timeout");
            }
            check(sent > 0 && ring.empty(), "concurrent WSS records");
            disconnect();
            std::cout << "Validated " << sent << " concurrent WSS records with compression, REST and S3" << std::endl;
        }
};

int main(int argc, char **argv) {
    if (argc == 6 && std::string_view(argv[0]) == "UnhumanClient")
        return Client::worker(argv);
    assert(argc == 3 && pinThread(0));
    destination = std::string("::127.0.0.1:") + argv[1];
    PersistenceTest test;
    test.run(argv[2]);
}
