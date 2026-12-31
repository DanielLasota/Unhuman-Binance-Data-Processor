#include "enums/DataSinkCfg.hpp"
#include "utils/Runtime.hpp"
#include <sstream>
#include <simdjson.h>
#include <cctype>
#include <filesystem>
#include <limits>
#include <set>
#include <stdexcept>
#include <arpa/inet.h>
#include <regex>
#include <sched.h>


namespace {
constexpr std::array cliIpKeys{
    "spotTradeIp",
    "usdMFuturesTradeIp",
    "coinMFuturesTradeIp",
    "spotDepthIp",
    "usdMFuturesDepthIp",
    "coinMFuturesDepthIp"
};
}

std::string DataSinkCfg::prettyPrint() const {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::boolalpha << "DataSinkCfg(\n"
           << "    sourcePath=" << (sourcePath.empty() ? "null" : jsonQuote(sourcePath)) << ",\n"
           << "    instruments=InstrumentMatrix(\n";

    const auto writePairs = [&](std::string_view name, const InstrumentMatrix::MarketInstruments &market) {
        const auto &pairs = market.pairs;
        output << "        " << name << "={pairs: [";
        for (std::size_t i = 0; i < pairs.size(); ++i)
            output << (i ? ",\n            " : "\n            ") << jsonQuote(pairs[i]);
        if (!pairs.empty())
            output << "\n        ";
        output << "], streamTypes: [";
        const auto &streamTypes = market.streamTypes;
        for (std::size_t i = 0; i < streamTypes.size(); ++i)
            output << (i ? ", " : "") << jsonQuote(streamTypes[i] == StreamType::TradeStream ? "Trade" : "Depth");
        output << "]},\n";
    };

    writePairs("spot", instruments.spot);
    writePairs("usdMFutures", instruments.usdMFutures);
    writePairs("coinMFutures", instruments.coinMFutures);
    output << "    ),\n    time=TimeCfg(\n"
           << "        fileDurationSeconds=" << time.fileDurationSeconds << ",\n"
           << "        snapshotIntervalSeconds=" << time.snapshotIntervalSeconds << ",\n"
           << "        wsLifetimeSeconds=" << time.wsLifetimeSeconds << "\n"
           << "    ),\n    saveTarget=" << jsonQuote(toString(saveTarget)) << ",\n"
           << "    sCfg=sCfg(\n";
    output << "        savePath=" << jsonQuote(sCfg.savePath) << ",\n"
           << "        showLogo=" << sCfg.showLogo << ",\n"
           << "        connTimeOutS=" << sCfg.connTimeOutS << ",\n"
           << "        uploadRetryIntervalS=" << sCfg.uploadRetryIntervalS << ",\n"
           << "        emergencyRetryIntervalS=" << sCfg.emergencyRetryIntervalS << ",\n"
           << "        snapshots=" << sCfg.snapshots << ",\n"
           << "        dpdk_nic=" << sCfg.dpdkNic.pci << ", non_dpdk_nic=" << sCfg.nonDpdkNic.pci << ",\n"
           << "        dpdkCpu=" << sCfg.dpdkCpu << ", immediateAck=" << sCfg.immediateAck << ",\n"
           << "        downstreamCpu=" << sCfg.downstreamCpu << ",\n"
           << "        ingressCpus=[";
    for (std::size_t i = 0; i < sCfg.cliCpus.size(); ++i)
        output << (i ? ", " : "") << sCfg.cliCpus[i];
    output << "],\n";
    for (std::size_t i = 0; i < cliIpKeys.size(); ++i)
        output << "        " << cliIpKeys[i] << "=" << jsonQuote(sCfg.cliIps[i]) << ",\n";
    output << "        caFile=" << jsonQuote(sCfg.caFile) << "\n    )\n)";
    return output.str();
}

void DataSinkCfg::validate() {
    const auto &dpdk = sCfg.dpdkNic;
    const auto &kernel = sCfg.nonDpdkNic;
    auto ipv4 = [](const std::string &address) {
        in_addr ip{};
        if (address.contains('\0') || inet_pton(AF_INET, address.c_str(), &ip) != 1 || !ip.s_addr ||
            (ntohl(ip.s_addr) >> 24) >= 224 || (ntohl(ip.s_addr) >> 24) == 127)
            throw std::invalid_argument("Invalid ENI IPv4 address");
        return ntohl(ip.s_addr);
    };
    for (const auto *nic : {&dpdk, &kernel}) {
        if (!std::regex_match(nic->pci, std::regex("[0-9a-f]{4}:[0-9a-f]{2}:[01][0-9a-f]\\.[0-7]")) ||
            !std::regex_match(nic->mac, std::regex("([0-9a-f]{2}:){5}[0-9a-f]{2}")))
            throw std::invalid_argument("Invalid NIC PCI BDF or MAC");
        ipv4(nic->address);
    }
    if (dpdk.pci == kernel.pci || dpdk.mac == kernel.mac || dpdk.address == kernel.address ||
        dpdk.prefix < 1 || dpdk.prefix > 30 || dpdk.gateway == dpdk.address ||
        (ipv4(dpdk.gateway) ^ ipv4(dpdk.address)) >> (32 - dpdk.prefix))
        throw std::invalid_argument("ENIs must be distinct and the DPDK gateway must be on link");
    if (sCfg.downstreamCpu < 0 || sCfg.downstreamCpu >= CPU_SETSIZE || sCfg.dpdkCpu < 0 || sCfg.dpdkCpu >= CPU_SETSIZE ||
        sCfg.downstreamCpu == sCfg.dpdkCpu || !instruments.coinMFutures.pairs.empty())
        throw std::invalid_argument("Use separate PMD and downstream CPUs and only Spot / USD-M");
    for (std::size_t i = 0; i < cliIpKeys.size(); ++i) {
        if (sCfg.cliCpus[i] < 0 || sCfg.cliCpus[i] >= CPU_SETSIZE)
            throw std::invalid_argument("Invalid Client CPU");
        const auto &ip = sCfg.cliIps[i];
        in_addr address{};
        if (!ip.empty() &&
            (ip.contains('\0') ||
             inet_pton(AF_INET, ip.c_str(), &address) != 1))
            throw std::invalid_argument(std::string("Invalid sCfg.") + cliIpKeys[i]);
    }
    const auto markets = instruments.getMarkets();
    if (markets.empty())
        throw std::invalid_argument("Configure at least one instrument");
    for (const auto market : markets) {
        const auto &streams = instruments.getStreamTypes(market);
        if (std::set<StreamType>(streams.begin(), streams.end()).size() != streams.size())
            throw std::invalid_argument("Duplicate stream type");
        std::set<std::string> seen;
        auto &pairs = instruments.getPairs(market);
        if (pairs.size() > 1024)
            throw std::invalid_argument("Maximum 1024 streams per connection");
        for (auto &pair : pairs) {
            if (pair.empty())
                throw std::invalid_argument("Invalid instrument name");
            for (auto &ch : pair) {
                if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_')
                    throw std::invalid_argument("Invalid instrument name");
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (!seen.insert(pair).second)
                throw std::invalid_argument("Duplicate instrument");
        }
    }
    if (time.fileDurationSeconds <= 0 || time.snapshotIntervalSeconds <= 0 || time.wsLifetimeSeconds <= 0)
        throw std::invalid_argument("Time intervals must be positive");
    if (static_cast<std::int64_t>(time.wsLifetimeSeconds) + sCfg.connTimeOutS >= 86400)
        throw std::invalid_argument("WebSocket rotation must leave time for connection setup before 24 hours");
    if (sCfg.connTimeOutS <= 0)
        throw std::invalid_argument("sCfg.connTimeOutS must be positive");
    if (sCfg.uploadRetryIntervalS < 0)
        throw std::invalid_argument("sCfg.uploadRetryIntervalS must not be negative");
    if (sCfg.emergencyRetryIntervalS <= 0)
        throw std::invalid_argument("sCfg.emergencyRetryIntervalS must be positive");
    if (sCfg.savePath.empty())
        throw std::invalid_argument("savePath must not be empty");
    if (saveTarget == SaveTargetEnum::Backblaze) {
        if (!blobConnParams)
            blobConnParams.emplace();
        blobConnParams->loadEnvironment();
        const auto &p = *blobConnParams;
        if (!p.backblazeAccessKeyId || p.backblazeAccessKeyId->empty() || !p.backblazeSecretAccessKey ||
            p.backblazeSecretAccessKey->empty() || !p.backblazeEndpointUrl || p.backblazeEndpointUrl->empty() ||
            !p.backblazeBucketName || p.backblazeBucketName->empty())
            throw std::invalid_argument(
                "Missing Backblaze configuration; supply credentials through blobConnParamsEnv or environment variables"
            );
        auto &endpoint = *blobConnParams->backblazeEndpointUrl;
        if (endpoint.starts_with("s3.") &&
            (endpoint.ends_with(".backblazeb2.com") || endpoint.ends_with(".backblazeb2.com/")))
            endpoint.insert(0, "https://");
    }
    std::filesystem::create_directories(sCfg.savePath);
}

DataSinkCfg DataSinkCfg::fromFile(const std::string &path) {
    DataSinkCfg cfg;
    cfg.sourcePath = std::filesystem::absolute(path).string();
    simdjson::dom::parser parser;
    auto document = parser.load(cfg.sourcePath).value();
    auto readString = [](simdjson::dom::element object, const char *key, std::string &value) {
        auto item = object[key];
        if (item.error() != simdjson::NO_SUCH_FIELD)
            value = item.get_string().value();
    };
    auto readInt = [](simdjson::dom::element object, const char *key, auto &value) {
        auto item = object[key];
        if (item.error() == simdjson::NO_SUCH_FIELD)
            return;
        std::int64_t number = item.get_int64();
        using Value = std::remove_reference_t<decltype(value)>;
        if (number < 0 ||
            static_cast<std::uint64_t>(number) > static_cast<std::uint64_t>(std::numeric_limits<Value>::max()))
            throw std::invalid_argument(std::string("Invalid ") + key);
        value = static_cast<Value>(number);
    };
    auto readNic = [&](const char *key, Nic &nic) {
        simdjson::dom::element item = document[key];
        readString(item, "pci", nic.pci);
        readString(item, "mac", nic.mac);
        readString(item, "address", nic.address);
        readString(item, "gateway", nic.gateway);
        readInt(item, "prefix", nic.prefix);
    };
    readNic("dpdk_nic", cfg.sCfg.dpdkNic);
    readNic("non_dpdk_nic", cfg.sCfg.nonDpdkNic);
    auto readBool = [](simdjson::dom::element object, const char *key, bool &value) {
        auto item = object[key];
        if (item.error() != simdjson::NO_SUCH_FIELD)
            value = item.get_bool();
    };
    simdjson::dom::element instruments = document["instruments"];
    for (auto [key, market] :
         {std::pair{"spot", Market::Spot},
          {"usdMFutures", Market::UsdMFutures},
          {"coinMFutures", Market::CoinMFutures}}) {
        simdjson::dom::element item;
        if (instruments[key].get(item) == simdjson::NO_SUCH_FIELD)
            continue;
        const auto pairs = item.is_array() ? item : simdjson::dom::element(item["pairs"]);
        for (auto pair : pairs.get_array())
            cfg.instruments.getPairs(market).emplace_back(std::string_view(pair.get_string()));
        if (item.is_array() || item["streamTypes"].error() == simdjson::NO_SUCH_FIELD)
            continue;
        auto &streamTypes = cfg.instruments.getStreamTypes(market);
        streamTypes.clear();
        for (auto streamType : item["streamTypes"].get_array()) {
            const std::string_view name = streamType.get_string();
            if (name == "Depth")
                streamTypes.push_back(StreamType::DifferenceDepthStream);
            else if (name == "Trade")
                streamTypes.push_back(StreamType::TradeStream);
            else
                throw std::invalid_argument("Unknown streamType");
        }
    }
    simdjson::dom::element time;
    if (!document["time"].get(time)) {
        readInt(time, "fileDurationSeconds", cfg.time.fileDurationSeconds);
        readInt(time, "snapshotIntervalSeconds", cfg.time.snapshotIntervalSeconds);
        readInt(time, "wsLifetimeSeconds", cfg.time.wsLifetimeSeconds);
    }
    std::string saveTarget = "json";
    readString(document, "saveTarget", saveTarget);
    if (saveTarget == "json")
        cfg.saveTarget = SaveTargetEnum::Json;
    else if (saveTarget == "zip")
        cfg.saveTarget = SaveTargetEnum::Zip;
    else if (saveTarget == "backblaze")
        cfg.saveTarget = SaveTargetEnum::Backblaze;
    else
        throw std::invalid_argument("Unknown saveTarget");
    simdjson::dom::element sCfg;
    if (document["sCfg"].get(sCfg) == simdjson::NO_SUCH_FIELD)
        throw std::invalid_argument("Missing sCfg configuration");
    for (const auto key :
         {"connTimeOutS", "uploadRetryIntervalS", "emergencyRetryIntervalS", "downstreamCpu", "dpdkCpu", "ingressCpus"})
        if (sCfg[key].error() == simdjson::NO_SUCH_FIELD)
            throw std::invalid_argument(std::string("Missing sCfg.") + key);
    for (const auto key : {"srbCapacityBytes", "slabCount", "slabBytes", "largeSlabCount", "batchSize", "drainBytes"})
        if (!sCfg[key].error())
            throw std::invalid_argument(std::string("Removed sCfg setting: ") + key);
    auto &r = cfg.sCfg;
    readString(sCfg, "savePath", r.savePath);
    readBool(sCfg, "showLogo", r.showLogo);
    readInt(sCfg, "connTimeOutS", r.connTimeOutS);
    for (std::size_t i = 0; i < cliIpKeys.size(); ++i)
        readString(sCfg, cliIpKeys[i], r.cliIps[i]);
    readInt(sCfg, "uploadRetryIntervalS", r.uploadRetryIntervalS);
    readInt(sCfg, "emergencyRetryIntervalS", r.emergencyRetryIntervalS);
    readInt(sCfg, "downstreamCpu", r.downstreamCpu);
    readInt(sCfg, "dpdkCpu", r.dpdkCpu);
    readBool(sCfg, "immediateAck", r.immediateAck);
    readBool(sCfg, "snapshots", r.snapshots);
    readString(sCfg, "caFile", r.caFile);
    std::size_t i = 0;
    for (auto cpu : sCfg["ingressCpus"].get_array()) {
        std::int64_t number = cpu.get_int64();
        if (i >= r.cliCpus.size() || number < 0 || number > 65535)
            throw std::invalid_argument("Invalid ingress CPU");
        r.cliCpus[i++] = static_cast<int>(number);
    }
    if (i != r.cliCpus.size())
        throw std::invalid_argument("ingressCpus must contain six entries");
    std::string blobConnParamsEnv;
    readString(document, "blobConnParamsEnv", blobConnParamsEnv);
    if (!blobConnParamsEnv.empty()) {
        cfg.blobConnParams.emplace();
        cfg.blobConnParams->loadEnvFile(
            std::filesystem::path(cfg.sourcePath).parent_path() / std::filesystem::path(blobConnParamsEnv)
        );
    }
    simdjson::dom::element blob;
    if (!document["blobConnParams"].get(blob)) {
        if (!cfg.blobConnParams)
            cfg.blobConnParams.emplace();
        std::string endpoint;
        std::string bucket;
        readString(blob, "backblazeEndpointUrl", endpoint);
        readString(blob, "backblazeBucketName", bucket);
        if (!endpoint.empty())
            cfg.blobConnParams->backblazeEndpointUrl = endpoint;
        if (!bucket.empty())
            cfg.blobConnParams->backblazeBucketName = bucket;
    }
    cfg.validate();
    return cfg;
}
