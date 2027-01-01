#include "enums/DataSinkCfg.hpp"
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>


int main(int argc, char **argv) {
    if (argc == 2) {
        auto cfg = DataSinkCfg::fromFile(argv[1]);
        if (!cfg) {
            std::cout << cfg.error() << '\n';
            return 1;
        }
        std::size_t lanes{};
        for (const auto market : cfg->instruments.getMarkets())
            lanes += cfg->instruments.getStreamTypes(market).size();
        std::cout << "Validated sink configuration with " << lanes << " WebSocket lanes\n";
        return 0;
    }
    assert(argc == 1);
    namespace fs = std::filesystem;
    constexpr std::string_view json = R"({
      "dpdk_nic":{"pci":"0000:28:00.0","mac":"02:00:00:00:00:02","address":"10.1.2.3","gateway":"10.1.2.1","prefix":24},
      "non_dpdk_nic":{"pci":"0000:27:00.0","mac":"02:00:00:00:00:01","address":"10.1.2.4"},
      "instruments":{"spot":{"pairs":["BTCUSDT"],"streamTypes":["Depth","Trade"]},"usdMFutures":["ETHUSDT"]},
      "time":{"fileDurationSeconds":60,"snapshotIntervalSeconds":600,"wsLifetimeSeconds":82800},
      "sCfg":{"connTimeOutS":15,"savePath":".","uploadRetryIntervalS":0,"emergencyRetryIntervalS":300,
      "downstreamCpu":0,"dpdkCpu":1,"ingressCpus":[2,2,2,3,3,3],"immediateAck":true},
      "saveTarget":"json"
    })";
    char folder[] = "configuration-XXXXXX";
    assert(mkdtemp(folder));
    const auto file = fs::path(folder) / "test.json";
    const auto load = [&](std::string_view from, std::string_view to) {
        std::string text(json);
        auto at = text.find(from);
        assert(at != text.npos);
        text.replace(at, from.size(), to);
        std::ofstream(file) << text;
        return DataSinkCfg::fromFile(file);
    };
    assert(!DataSinkCfg::fromFile(file));
    auto cfg = load("", "");
    assert(cfg && cfg->sourcePath == fs::absolute(file).string());
    assert(cfg->instruments.spot.pairs.front() == "btcusdt" && cfg->instruments.usdMFutures.pairs.front() == "ethusdt");
    assert(cfg->instruments.usdMFutures.streamTypes.size() == 2 && cfg->sCfg.immediateAck);
    assert(cfg->sCfg.dpdkNic.gateway == "10.1.2.1" && cfg->sCfg.nonDpdkNic.pci == "0000:27:00.0");
    assert(cfg->prettyPrint().contains("sourcePath=") && DataSinkCfg{}.prettyPrint().contains("sourcePath=null"));
    assert(!load("\"dpdk_nic\"", "\"nic\""));
    assert(!load("\"json\"", "\"json\",\"saveTarget\":\"backblaze\""));
    assert(!load("\"prefix\":24", "\"prefix\":24,\"prefix\":25"));
    assert(!load("\"downstreamCpu\":0", "\"downstreamCpu\":0,\"downstreamCpu\":1"));
    assert(!load("0000:28:00.0", "0000:27:00.0"));
    assert(!load("00:02\"", "00:01\""));
    assert(!load("10.1.2.3", "10.1.2.4"));
    assert(!load("10.1.2.1", "10.1.3.1"));
    assert(!load("10.1.2.1", "0.0.0.0"));
    assert(!load("10.1.2.4", "10.1.2.4\\u0000x"));
    assert(!load("\"prefix\":24", "\"prefix\":0"));
    assert(!load("\"prefix\":24", "\"prefix\":-1"));
    assert(!load("\"prefix\":24", "\"prefix\":4294967297"));
    assert(!load("82800", "86399"));
    assert(!load("\"dpdkCpu\":1", "\"dpdkCpu\":0"));
    auto shared = load("\"downstreamCpu\":0", "\"downstreamCpu\":5");
    assert(shared && shared->sCfg.getQFeederCpu() == 5 && shared->prettyPrint().contains("qFeederCpu=5"));
    auto separate = load("true", "true,\"qFeederCpu\":6");
    assert(separate && separate->sCfg.getQFeederCpu() == 6 && separate->prettyPrint().contains("qFeederCpu=6"));
    assert(!load("true", "true,\"qFeederCpu\":1"));
    assert(!load("true", "true,\"qFeederCpu\":-1"));
    assert(!load("true", "true,\"qFeederCpu\":99999"));
    assert(!load("true", "true,\"qFeederCpu\":null"));
    assert(!load("downstreamCpu", "wrong"));
    assert(!load("[2,2,2,3,3,3]", "[2,3]"));
    assert(!load("[2,2,2,3,3,3]", "[2,2,2,3,3,null]"));
    assert(!load("true", "\"true\""));
    assert(!load("true", "true,\"srbCapacityBytes\":64"));
    assert(!load("\"BTCUSDT\"", "\"BTCUSDT\",\"btcusdt\""));
    assert(!load("\"BTCUSDT\"", "null"));
    assert(!load("\"Depth\",\"Trade\"", "\"Depth\",\"Depth\""));
    assert(!load("usdMFutures", "coinMFutures"));
    assert(!load("\"sCfg\"", "\"scfg\""));
    assert(!load("\"sCfg\"", "\"sCfg\":null,\"x\""));
    assert(!load("true", "false,\"spotTradeIp\":\"127.0.0.1:443\""));
    assert(!load("true", "false,\"spotTradeIp\":\"::1\""));
    assert(!load("true", "{"));
    const auto env = fs::path(folder) / "test.env";
    const auto cloud = [&] {
        return load(
            R"("json")",
            R"("backblaze","blobConnParamsEnv":"test.env","blobConnParams":{"backblazeBucketName":"override"})"
        );
    };
    assert(!cloud());
    std::ofstream(env) << "invalid text";
    assert(!cloud());
    assert(!setenv("BACKBLAZE_ENDPOINT_URL", "s3.us-west-001.backblazeb2.com", 1));
    assert(!setenv("BACKBLAZE_ACCESS_KEY_ID", "environment", 1));
    std::ofstream(env) << "BACKBLAZE_BUCKET_NAME=file\nexport BACKBLAZE_ACCESS_KEY_ID='from-file' # test\n"
                          "BACKBLAZE_SECRET_ACCESS_KEY=example-secret\n";
    cfg = cloud();
    assert(cfg && cfg->blobConnParams);
    const auto &params = *cfg->blobConnParams;
    assert(params.backblazeEndpointUrl == "https://s3.us-west-001.backblazeb2.com");
    assert(params.backblazeBucketName == "override" && params.backblazeAccessKeyId == "from-file");
    assert(!cfg->prettyPrint().contains("example-secret") && !cfg->prettyPrint().contains("from-file"));
    std::ofstream(env) << "BACKBLAZE_ACCESS_KEY_ID=\nBACKBLAZE_SECRET_ACCESS_KEY=example\n";
    assert(!cloud());
    assert(fs::remove(env) && fs::remove(file) && fs::remove(folder));
}
