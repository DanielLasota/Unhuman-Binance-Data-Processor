#include "enums/DataSinkCfg.hpp"
#include "utils/Runtime.hpp"
#include <sstream>
#include <simdjson.h>
#include <algorithm>
#include <bit>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>

namespace {
std::string_view trim(
    std::string_view value
) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

void loadEnvFile(
    const std::filesystem::path &path,
    BlobConnParams &blobConnParams
) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("Cannot open envFile");
    std::string line;
    std::size_t lineNumber = 0;
    while (std::getline(file, line)) {
        ++lineNumber;
        std::string_view text = line;
        if (lineNumber == 1 && text.starts_with("\xEF\xBB\xBF"))
            text.remove_prefix(3);
        text = trim(text);
        if (text.empty() || text.starts_with('#'))
            continue;
        if (text.starts_with("export ") || text.starts_with("export\t"))
            text = trim(text.substr(6));
        const auto separator = text.find('=');
        auto invalidLine = [&] {
            throw std::invalid_argument("Invalid envFile assignment at line " + std::to_string(lineNumber));
        };
        if (separator == std::string_view::npos)
            invalidLine();
        const auto name = trim(text.substr(0, separator));
        if (name.empty() || !(std::isalpha(static_cast<unsigned char>(name.front())) || name.front() == '_') || !std::ranges::all_of(name, [](unsigned char ch) {
                return std::isalnum(ch) || ch == '_';
            }))
            invalidLine();
        auto value = trim(text.substr(separator + 1));
        if (!value.empty() && (value.front() == '\'' || value.front() == '"')) {
            const auto closing = value.find(value.front(), 1);
            if (closing == std::string_view::npos)
                invalidLine();
            const auto suffix = trim(value.substr(closing + 1));
            if (!suffix.empty() && !suffix.starts_with('#'))
                invalidLine();
            value = value.substr(1, closing - 1);
        } else {
            for (std::size_t i = 0; i < value.size(); ++i) {
                if (value[i] == '#' && (i == 0 || value[i - 1] == ' ' || value[i - 1] == '\t')) {
                    value = trim(value.substr(0, i));
                    break;
                }
            }
        }
        for (auto [key, field] : {std::pair{"BACKBLAZE_ACCESS_KEY_ID", &blobConnParams.backblazeAccessKeyId}, std::pair{"BACKBLAZE_SECRET_ACCESS_KEY", &blobConnParams.backblazeSecretAccessKey}, std::pair{"BACKBLAZE_ENDPOINT_URL", &blobConnParams.backblazeEndpointUrl}, std::pair{"BACKBLAZE_BUCKET_NAME", &blobConnParams.backblazeBucketName}}) {
            if (name == key)
                *field = std::string(value);
        }
    }
    if (file.bad())
        throw std::runtime_error("Cannot read envFile");
}
}


std::string DataSinkCfg::prettyPrint() const {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::boolalpha << "DataSinkCfg(\n    instruments=InstrumentMatrix(\n";
    const auto writePairs = [&](std::string_view name, const std::vector<std::string> &pairs) {
        output << "        " << name << "=[";
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            if (i)
                output << ',';
            output << "\n            " << jsonQuote(pairs[i]);
        }
        if (!pairs.empty())
            output << "\n        ";
        output << "],\n";
    };
    writePairs("spot", instruments.spot);
    writePairs("usdMFutures", instruments.usdMFutures);
    writePairs("coinMFutures", instruments.coinMFutures);
    output << "    ),\n    time=TimeCfg(\n"
           << "        fileDurationSeconds=" << time.fileDurationSeconds << ",\n"
           << "        snapshotIntervalSeconds=" << time.snapshotIntervalSeconds << ",\n"
           << "        wsLifetimeSeconds=" << time.wsLifetimeSeconds << "\n"
           << "    ),\n    saveTarget=" << jsonQuote(toString(saveTarget)) << ",\n"
           << "    savePath=" << jsonQuote(savePath) << ",\n"
           << "    showLogo=" << showLogo << ",\n"
           << "    runtime=RuntimeCfg(\n";
    output << "        slabCount=" << runtime.slabCount << ",\n";
    output << "        slabBytes=" << runtime.slabBytes << ",\n";
    output << "        largeSlabCount=" << runtime.largeSlabCount << ",\n";
    output << "        maxMessageBytes=" << runtime.maxMessageBytes << ",\n";
    output << "        batchSize=" << runtime.batchSize << ",\n";
    output << "        drainBytes=" << runtime.drainBytes << ",\n";
    output << "        archiveSegmentBytes=" << runtime.archiveSegmentBytes << ",\n";
    output << "        archiveSegmentRecords=" << runtime.archiveSegmentRecords << ",\n";
    output << "        maxSpoolBytes=" << runtime.maxSpoolBytes << ",\n";
    output << "        overlapTimeoutSeconds=" << runtime.overlapTimeoutSeconds << ",\n";
    output << "        connectTimeoutSeconds=" << runtime.connectTimeoutSeconds << ",\n";
    output << "        retryDelaySeconds=" << runtime.retryDelaySeconds << ",\n";
    output << "        retryIntervalSeconds=" << runtime.retryIntervalSeconds << ",\n";
    output << "        pinThreads=" << runtime.pinThreads << ",\n";
    output << "        snapshots=" << runtime.snapshots << ",\n";
    output << "        downstreamCpu=" << runtime.downstreamCpu << ",\n";
    output << "        ingressCpus=[";
    for (std::size_t i = 0; i < runtime.ingressCpus.size(); ++i)
        output << (i ? ", " : "") << runtime.ingressCpus[i];
    output << "],\n";
    const auto writeUrls = [&](std::string_view name, const auto &urls) {
        output << "        " << name << "=[";
        for (std::size_t i = 0; i < urls.size(); ++i)
            output << (i ? ", " : "") << (urls[i].empty() ? "\"default\"" : "\"<configured>\"");
        output << "],\n";
    };
    writeUrls("streamUrls", runtime.streamUrls);
    writeUrls("snapshotUrls", runtime.snapshotUrls);
    output << "        caFile=" << jsonQuote(runtime.caFile) << "\n    )\n)";
    return output.str();
}

void DataSinkCfg::validate() {
    if (instruments.getMarkets().empty())
        throw std::invalid_argument("Configure at least one instrument");
    for (auto market : instruments.getMarkets()) {
        std::set<std::string> seen;
        auto &pairs = instruments.getPairs(market);
        if (pairs.size() > 1024)
            throw std::invalid_argument("Maximum 1024 streams per connection");
        for (auto &pair : pairs) {
            if (pair.empty() || !std::ranges::all_of(pair, [](unsigned char ch) {
                    return std::isalnum(ch) || ch == '_';
                }))
                throw std::invalid_argument("Invalid instrument name");
            std::ranges::transform(pair, pair.begin(), [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
            if (!seen.insert(pair).second)
                throw std::invalid_argument("Duplicate instrument");
        }
    }
    if (time.fileDurationSeconds <= 0 || time.snapshotIntervalSeconds <= 0 || time.wsLifetimeSeconds <= 0)
        throw std::invalid_argument("Time intervals must be positive");
    if (static_cast<std::int64_t>(time.wsLifetimeSeconds) + runtime.overlapTimeoutSeconds + runtime.connectTimeoutSeconds >= 86400)
        throw std::invalid_argument("WebSocket rotation must leave time for overlap before 24 hours");
    if (runtime.slabCount < 2 || runtime.slabCount > 65536 || runtime.largeSlabCount < 2 || runtime.largeSlabCount > 1024 || runtime.slabBytes < 4096 || runtime.slabBytes > runtime.maxMessageBytes || runtime.maxMessageBytes > 64 * 1024 * 1024 || runtime.batchSize < 1 || runtime.batchSize > 64 || runtime.drainBytes < runtime.maxMessageBytes || runtime.archiveSegmentBytes < runtime.maxMessageBytes || runtime.archiveSegmentRecords == 0 || runtime.maxSpoolBytes < runtime.archiveSegmentBytes || runtime.overlapTimeoutSeconds <= 0 || runtime.connectTimeoutSeconds <= 0 || runtime.retryDelaySeconds < 0 || runtime.retryIntervalSeconds <= 0)
        throw std::invalid_argument("Invalid runtime memory, batch or timeout limits");
    if (savePath.empty())
        throw std::invalid_argument("savePath must not be empty");
    if (saveTarget == SaveTargetEnum::Backblaze) {
        if (!blobConnParams)
            blobConnParams.emplace();
        blobConnParams->loadEnvironment();
        const auto &p = *blobConnParams;
        if (!p.backblazeAccessKeyId || p.backblazeAccessKeyId->empty() || !p.backblazeSecretAccessKey || p.backblazeSecretAccessKey->empty() || !p.backblazeEndpointUrl || p.backblazeEndpointUrl->empty() || !p.backblazeBucketName || p.backblazeBucketName->empty())
            throw std::invalid_argument("Missing Backblaze configuration; supply credentials through envFile or environment variables");
        auto &endpoint = *blobConnParams->backblazeEndpointUrl;
        if (endpoint.starts_with("s3.") && (endpoint.ends_with(".backblazeb2.com") || endpoint.ends_with(".backblazeb2.com/")))
            endpoint.insert(0, "https://");
    }
    std::filesystem::create_directories(savePath);
}

DataSinkCfg DataSinkCfg::fromFile(
    const std::string &path
) {
    simdjson::dom::parser parser;
    auto document = parser.load(path).value();
    DataSinkCfg cfg;
    auto readString = [](simdjson::dom::element object, const char *key, std::string &value) {
        simdjson::dom::element item;
        if (object[key].get(item) == simdjson::NO_SUCH_FIELD)
            return;
        value = std::string(std::string_view(item.get_string()));
    };
    auto readInt = [](simdjson::dom::element object, const char *key, auto &value) {
        simdjson::dom::element item;
        if (object[key].get(item) == simdjson::NO_SUCH_FIELD)
            return;
        std::int64_t number = item.get_int64();
        using Value = std::remove_reference_t<decltype(value)>;
        if (number < 0 || static_cast<std::uint64_t>(number) > static_cast<std::uint64_t>(std::numeric_limits<Value>::max()))
            throw std::invalid_argument(std::string("Invalid ") + key);
        value = static_cast<Value>(number);
    };
    auto readBool = [](simdjson::dom::element object, const char *key, bool &value) {
        simdjson::dom::element item;
        if (object[key].get(item) == simdjson::NO_SUCH_FIELD)
            return;
        value = item.get_bool();
    };
    simdjson::dom::element instruments = document["instruments"];
    for (auto [key, market] : {std::pair{"spot", Market::Spot}, {"usdMFutures", Market::UsdMFutures}, {"coinMFutures", Market::CoinMFutures}}) {
        simdjson::dom::element pairs;
        if (instruments[key].get(pairs) == simdjson::NO_SUCH_FIELD)
            continue;
        for (auto pair : pairs.get_array())
            cfg.instruments.getPairs(market).emplace_back(std::string_view(pair.get_string()));
    }
    simdjson::dom::element time;
    if (!document["time"].get(time)) {
        readInt(time, "fileDurationSeconds", cfg.time.fileDurationSeconds);
        readInt(time, "snapshotIntervalSeconds", cfg.time.snapshotIntervalSeconds);
        readInt(time, "wsLifetimeSeconds", cfg.time.wsLifetimeSeconds);
    }
    std::string saveTarget = "json";
    readString(document, "saveTarget", saveTarget);
    bool found = false;
    for (auto target : {SaveTargetEnum::Json, SaveTargetEnum::Zip, SaveTargetEnum::Backblaze, SaveTargetEnum::ListenOnlyForTestPurposes}) {
        if (saveTarget == toString(target)) {
            cfg.saveTarget = target;
            found = true;
        }
    }
    if (!found)
        throw std::invalid_argument("Unknown saveTarget");
    readString(document, "savePath", cfg.savePath);
    readBool(document, "showLogo", cfg.showLogo);
    simdjson::dom::element runtime;
    if (!document["runtime"].get(runtime)) {
        auto &r = cfg.runtime;
        readInt(runtime, "slabCount", r.slabCount);
        readInt(runtime, "slabBytes", r.slabBytes);
        readInt(runtime, "largeSlabCount", r.largeSlabCount);
        readInt(runtime, "maxMessageBytes", r.maxMessageBytes);
        readInt(runtime, "batchSize", r.batchSize);
        readInt(runtime, "drainBytes", r.drainBytes);
        readInt(runtime, "archiveSegmentBytes", r.archiveSegmentBytes);
        readInt(runtime, "archiveSegmentRecords", r.archiveSegmentRecords);
        readInt(runtime, "maxSpoolBytes", r.maxSpoolBytes);
        readInt(runtime, "overlapTimeoutSeconds", r.overlapTimeoutSeconds);
        readInt(runtime, "connectTimeoutSeconds", r.connectTimeoutSeconds);
        readInt(runtime, "retryDelaySeconds", r.retryDelaySeconds);
        readInt(runtime, "retryIntervalSeconds", r.retryIntervalSeconds);
        readInt(runtime, "downstreamCpu", r.downstreamCpu);
        readBool(runtime, "pinThreads", r.pinThreads);
        readBool(runtime, "snapshots", r.snapshots);
        readString(runtime, "caFile", r.caFile);
        auto readStrings = [&](const char *key, auto &values) {
            simdjson::dom::element list;
            if (runtime[key].get(list) == simdjson::NO_SUCH_FIELD)
                return;
            std::size_t i = 0;
            for (auto value : list.get_array()) {
                if (i >= values.size())
                    throw std::invalid_argument(std::string("Too many ") + key);
                values[i++] = std::string(std::string_view(value.get_string()));
            }
            if (i != values.size())
                throw std::invalid_argument(std::string("Wrong array length: ") + key);
        };
        readStrings("streamUrls", r.streamUrls);
        readStrings("snapshotUrls", r.snapshotUrls);
        simdjson::dom::element cpus;
        if (!runtime["ingressCpus"].get(cpus)) {
            std::size_t i = 0;
            for (auto cpu : cpus.get_array()) {
                auto number = std::int64_t(cpu.get_int64());
                if (i >= r.ingressCpus.size() || number < 0 || number > 65535)
                    throw std::invalid_argument("Invalid ingress CPU");
                r.ingressCpus[i++] = static_cast<int>(number);
            }
            if (i != r.ingressCpus.size())
                throw std::invalid_argument("ingressCpus must contain six entries");
        }
    }
    std::string envFile;
    readString(document, "envFile", envFile);
    if (!envFile.empty()) {
        cfg.blobConnParams.emplace();
        loadEnvFile(std::filesystem::path(path).parent_path() / std::filesystem::path(envFile), *cfg.blobConnParams);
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
