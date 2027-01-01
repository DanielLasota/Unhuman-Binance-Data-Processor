#include "enums/DataSinkCfg.hpp"
#include "utils/Runtime.hpp"
#include <sstream>
#include <simdjson.h>
#include <cctype>
#include <filesystem>
#include <limits>
#include <set>
#include <type_traits>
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

bool uniqueKeys(simdjson::dom::element value) {
    simdjson::dom::object object;
    if (value.get_object().get(object))
        return true;
    std::set<std::string_view> keys;
    for (const auto field : object)
        if (!keys.insert(field.key).second || !uniqueKeys(field.value))
            return false;
    return true;
}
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
           << "        downstreamCpu=" << sCfg.downstreamCpu << ", qFeederCpu=" << sCfg.getQFeederCpu() << ",\n"
           << "        ingressCpus=[";
    for (std::size_t i = 0; i < sCfg.cliCpus.size(); ++i)
        output << (i ? ", " : "") << sCfg.cliCpus[i];
    output << "],\n";
    for (std::size_t i = 0; i < cliIpKeys.size(); ++i)
        output << "        " << cliIpKeys[i] << "=" << jsonQuote(sCfg.cliIps[i]) << ",\n";
    output << "        caFile=" << jsonQuote(sCfg.caFile) << "\n    )\n)";
    return output.str();
}

std::expected<void, std::string> DataSinkCfg::validate() {
    const auto &dpdk = sCfg.dpdkNic;
    const auto &kernel = sCfg.nonDpdkNic;
    auto ipv4 = [](const std::string &address) {
        in_addr ip{};
        if (address.contains('\0') || inet_pton(AF_INET, address.c_str(), &ip) != 1 || !ip.s_addr ||
            (ntohl(ip.s_addr) >> 24) >= 224 || (ntohl(ip.s_addr) >> 24) == 127)
            return 0U;
        return ntohl(ip.s_addr);
    };
    for (const auto *nic : {&dpdk, &kernel}) {
        if (!std::regex_match(nic->pci, std::regex("[0-9a-f]{4}:[0-9a-f]{2}:[01][0-9a-f]\\.[0-7]")) ||
            !std::regex_match(nic->mac, std::regex("([0-9a-f]{2}:){5}[0-9a-f]{2}")))
            return std::unexpected("Invalid NIC PCI BDF or MAC");
        if (!ipv4(nic->address))
            return std::unexpected("Invalid ENI IPv4 address");
    }
    if (dpdk.pci == kernel.pci || dpdk.mac == kernel.mac || dpdk.address == kernel.address || !ipv4(dpdk.gateway) ||
        dpdk.prefix < 1 || dpdk.prefix > 30 || dpdk.gateway == dpdk.address ||
        (ipv4(dpdk.gateway) ^ ipv4(dpdk.address)) >> (32 - dpdk.prefix))
        return std::unexpected("ENIs must be distinct and the DPDK gateway must be on link");
    if (sCfg.downstreamCpu < 0 || sCfg.downstreamCpu >= CPU_SETSIZE || sCfg.dpdkCpu < 0 ||
        sCfg.dpdkCpu >= CPU_SETSIZE || sCfg.downstreamCpu == sCfg.dpdkCpu || !instruments.coinMFutures.pairs.empty())
        return std::unexpected("Use separate PMD and downstream CPUs and only Spot / USD-M");
    const auto feeder = sCfg.getQFeederCpu();
    if (feeder < 0 || feeder >= CPU_SETSIZE || feeder == sCfg.dpdkCpu)
        return std::unexpected("Use a valid QFeeder CPU separate from the PMD");
    for (std::size_t i = 0; i < cliIpKeys.size(); ++i) {
        if (sCfg.cliCpus[i] < 0 || sCfg.cliCpus[i] >= CPU_SETSIZE)
            return std::unexpected("Invalid Client CPU");
        const auto &ip = sCfg.cliIps[i];
        in_addr address{};
        if (!ip.empty() && (ip.contains('\0') || inet_pton(AF_INET, ip.c_str(), &address) != 1))
            return std::unexpected(std::string("Invalid sCfg.") + cliIpKeys[i]);
    }
    const auto markets = instruments.getMarkets();
    if (markets.empty())
        return std::unexpected("Configure at least one instrument");
    for (const auto market : markets) {
        const auto &streams = instruments.getStreamTypes(market);
        for (auto type : streams)
            if (type != StreamType::TradeStream && type != StreamType::DifferenceDepthStream)
                return std::unexpected("Unsupported stream type");
        if (std::set<StreamType>(streams.begin(), streams.end()).size() != streams.size())
            return std::unexpected("Duplicate stream type");
        std::set<std::string> seen;
        auto &pairs = instruments.getPairs(market);
        if (pairs.size() > 1024)
            return std::unexpected("Maximum 1024 streams per connection");
        for (auto &pair : pairs) {
            if (pair.empty())
                return std::unexpected("Invalid instrument name");
            for (auto &ch : pair) {
                if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_')
                    return std::unexpected("Invalid instrument name");
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (!seen.insert(pair).second)
                return std::unexpected("Duplicate instrument");
        }
    }
    if (time.fileDurationSeconds <= 0 || time.snapshotIntervalSeconds <= 0 || time.wsLifetimeSeconds <= 0)
        return std::unexpected("Time intervals must be positive");
    if (static_cast<std::int64_t>(time.wsLifetimeSeconds) + sCfg.connTimeOutS >= 86400)
        return std::unexpected("WebSocket rotation must leave time for connection setup before 24 hours");
    if (sCfg.connTimeOutS <= 0)
        return std::unexpected("sCfg.connTimeOutS must be positive");
    if (sCfg.uploadRetryIntervalS < 0)
        return std::unexpected("sCfg.uploadRetryIntervalS must not be negative");
    if (sCfg.emergencyRetryIntervalS <= 0)
        return std::unexpected("sCfg.emergencyRetryIntervalS must be positive");
    if (sCfg.savePath.empty() || sCfg.savePath.contains('\0') || sCfg.caFile.contains('\0'))
        return std::unexpected("Invalid savePath or caFile");
    if (saveTarget != SaveTargetEnum::Backblaze && saveTarget != SaveTargetEnum::Zip &&
        saveTarget != SaveTargetEnum::Json)
        return std::unexpected("Unsupported save target");
    if (saveTarget == SaveTargetEnum::Backblaze) {
        if (!blobConnParams)
            blobConnParams.emplace();
        blobConnParams->loadEnvironment();
        const auto &p = *blobConnParams;
        if (!p.backblazeAccessKeyId || p.backblazeAccessKeyId->empty() || !p.backblazeSecretAccessKey ||
            p.backblazeSecretAccessKey->empty() || !p.backblazeEndpointUrl || p.backblazeEndpointUrl->empty() ||
            !p.backblazeBucketName || p.backblazeBucketName->empty())
            return std::unexpected("Supply Backblaze settings via blobConnParamsEnv or environment variables");
        auto &endpoint = *blobConnParams->backblazeEndpointUrl;
        if (endpoint.starts_with("s3.") &&
            (endpoint.ends_with(".backblazeb2.com") || endpoint.ends_with(".backblazeb2.com/")))
            endpoint.insert(0, "https://");
        if (p.region().empty())
            return std::unexpected("Invalid HTTPS Backblaze endpoint");
    }
    std::error_code error;
    std::filesystem::create_directories(sCfg.savePath, error);
    if (error)
        return std::unexpected("Cannot create output directory (" + error.message() + ")");
    return {};
}

std::expected<DataSinkCfg, std::string> DataSinkCfg::fromFile(const std::string &path) {
    using simdjson::dom::array;
    using simdjson::dom::element;
    DataSinkCfg cfg;
    std::error_code error;
    cfg.sourcePath = std::filesystem::absolute(path, error).string();
    if (error || path.contains('\0'))
        return std::unexpected("Invalid configuration path");
    simdjson::dom::parser parser;
    element document;
    if (const auto code = parser.load(cfg.sourcePath).get(document))
        return std::unexpected(std::string("Cannot load configuration (") + simdjson::error_message(code) + ")");
    if (!uniqueKeys(document))
        return std::unexpected("Duplicate configuration key");

    std::string invalid;
    const auto read = [&](element object, const char *key, auto &value) {
        if (!invalid.empty())
            return;
        auto item = object[key];
        if (item.error() == simdjson::NO_SUCH_FIELD)
            return;
        using Value = std::remove_reference_t<decltype(value)>;
        if constexpr (std::is_same_v<Value, std::string>) {
            std::string_view text;
            if (item.get_string().get(text) || text.contains('\0'))
                invalid = key;
            else
                value = text;
        } else if constexpr (std::is_same_v<Value, bool>) {
            if (item.get_bool().get(value))
                invalid = key;
        } else {
            std::int64_t number{};
            if (item.get_int64().get(number) || number < 0 || number > std::numeric_limits<Value>::max())
                invalid = key;
            else
                value = static_cast<Value>(number);
        }
    };
    auto &r = cfg.sCfg;
    for (auto [key, nic] : {std::pair{"dpdk_nic", &r.dpdkNic}, {"non_dpdk_nic", &r.nonDpdkNic}}) {
        element item;
        if (document[key].get(item) || !item.is_object())
            return std::unexpected(std::string("Missing or invalid ") + key);
        read(item, "pci", nic->pci);
        read(item, "mac", nic->mac);
        read(item, "address", nic->address);
        read(item, "gateway", nic->gateway);
        read(item, "prefix", nic->prefix);
    }
    element instruments;
    if (document["instruments"].get(instruments) || !instruments.is_object())
        return std::unexpected("Missing instruments");
    for (auto [key, market] :
         {std::pair{"spot", Market::Spot},
          {"usdMFutures", Market::UsdMFutures},
          {"coinMFutures", Market::CoinMFutures}}) {
        element item;
        if (instruments[key].get(item) == simdjson::NO_SUCH_FIELD)
            continue;
        array pairs;
        if (item.is_array() ? item.get_array().get(pairs) : item["pairs"].get_array().get(pairs))
            return std::unexpected(std::string("Invalid pair list for ") + key);
        for (auto pair : pairs) {
            std::string_view symbol;
            if (pair.get_string().get(symbol))
                return std::unexpected("Expected instrument string");
            cfg.instruments.getPairs(market).emplace_back(symbol);
        }
        if (item.is_array() || item["streamTypes"].error() == simdjson::NO_SUCH_FIELD)
            continue;
        array types;
        if (item["streamTypes"].get_array().get(types))
            return std::unexpected("Invalid streamTypes");
        auto &streams = cfg.instruments.getStreamTypes(market);
        streams.clear();
        for (auto type : types) {
            std::string_view name;
            if (type.get_string().get(name) || (name != "Depth" && name != "Trade"))
                return std::unexpected("Unknown streamType");
            streams.push_back(name == "Depth" ? StreamType::DifferenceDepthStream : StreamType::TradeStream);
        }
    }
    element time;
    if (document["time"].get(time) || !time.is_object())
        return std::unexpected("Missing time configuration");
    read(time, "fileDurationSeconds", cfg.time.fileDurationSeconds);
    read(time, "snapshotIntervalSeconds", cfg.time.snapshotIntervalSeconds);
    read(time, "wsLifetimeSeconds", cfg.time.wsLifetimeSeconds);
    std::string saveTarget = "json";
    read(document, "saveTarget", saveTarget);
    if (saveTarget == "json")
        cfg.saveTarget = SaveTargetEnum::Json;
    else if (saveTarget == "zip")
        cfg.saveTarget = SaveTargetEnum::Zip;
    else if (saveTarget == "backblaze")
        cfg.saveTarget = SaveTargetEnum::Backblaze;
    else
        return std::unexpected("Unknown saveTarget");
    element settings;
    if (document["sCfg"].get(settings) || !settings.is_object())
        return std::unexpected("Missing sCfg configuration");
    for (const auto key :
         {"connTimeOutS", "uploadRetryIntervalS", "emergencyRetryIntervalS", "downstreamCpu", "dpdkCpu", "ingressCpus"})
        if (settings[key].error() == simdjson::NO_SUCH_FIELD)
            return std::unexpected(std::string("Missing sCfg.") + key);
    for (const auto key : {"srbCapacityBytes", "slabCount", "slabBytes", "largeSlabCount", "batchSize", "drainBytes"})
        if (!settings[key].error())
            return std::unexpected(std::string("Removed sCfg setting ") + key);
    read(settings, "savePath", r.savePath);
    read(settings, "showLogo", r.showLogo);
    read(settings, "connTimeOutS", r.connTimeOutS);
    for (std::size_t i = 0; i < cliIpKeys.size(); ++i)
        read(settings, cliIpKeys[i], r.cliIps[i]);
    read(settings, "uploadRetryIntervalS", r.uploadRetryIntervalS);
    read(settings, "emergencyRetryIntervalS", r.emergencyRetryIntervalS);
    read(settings, "downstreamCpu", r.downstreamCpu);
    if (!settings["qFeederCpu"].error())
        read(settings, "qFeederCpu", r.qFeederCpu.emplace());
    read(settings, "dpdkCpu", r.dpdkCpu);
    read(settings, "immediateAck", r.immediateAck);
    read(settings, "snapshots", r.snapshots);
    read(settings, "caFile", r.caFile);
    array cpus;
    if (settings["ingressCpus"].get_array().get(cpus) || cpus.size() != r.cliCpus.size())
        return std::unexpected("ingressCpus must contain six entries");
    std::size_t i{};
    for (auto cpu : cpus) {
        std::int64_t number;
        if (cpu.get_int64().get(number) || number < 0 || number >= CPU_SETSIZE)
            return std::unexpected("Invalid ingress CPU");
        r.cliCpus[i++] = static_cast<int>(number);
    }
    std::string blobConnParamsEnv;
    read(document, "blobConnParamsEnv", blobConnParamsEnv);
    if (!invalid.empty())
        return std::unexpected("Invalid setting " + invalid);
    if (!blobConnParamsEnv.empty()) {
        cfg.blobConnParams.emplace();
        auto loaded =
            cfg.blobConnParams->loadEnvFile(std::filesystem::path(cfg.sourcePath).parent_path() / blobConnParamsEnv);
        if (!loaded)
            return std::unexpected(loaded.error());
    }
    element blob;
    if (!document["blobConnParams"].get(blob)) {
        if (!cfg.blobConnParams)
            cfg.blobConnParams.emplace();
        std::string endpoint;
        std::string bucket;
        read(blob, "backblazeEndpointUrl", endpoint);
        read(blob, "backblazeBucketName", bucket);
        if (!invalid.empty())
            return std::unexpected("Invalid setting " + invalid);
        if (!endpoint.empty())
            cfg.blobConnParams->backblazeEndpointUrl = endpoint;
        if (!bucket.empty())
            cfg.blobConnParams->backblazeBucketName = bucket;
    }
    if (auto valid = cfg.validate(); !valid)
        return std::unexpected(valid.error());
    return cfg;
}
