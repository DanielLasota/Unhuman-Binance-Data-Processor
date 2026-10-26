#include "core/ArchiveSegmentStore.hpp"
#include "core/Network.hpp"
#include "utils/FileUtils.hpp"
#include "utils/Runtime.hpp"
#include <array>
#include <fstream>
#include <sstream>

ArchiveSegmentStore::ArchiveSegmentStore(
    const DataSinkCfg &cfg
)
    : cfg(cfg),
      dataWriter(cfg),
      deadline(std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.fileDurationSeconds)) {
    std::array<unsigned char, 8> bytes;
    secureRandom(bytes.data(), bytes.size());
    constexpr char hex[] = "0123456789abcdef";
    for (auto byte : bytes) {
        sessionId += hex[byte >> 4];
        sessionId += hex[byte & 15];
    }
}

void ArchiveSegmentStore::append(
    Market market,
    StreamType streamType,
    std::string_view pair,
    const MsgRef &msg,
    std::string_view payload
) {
    if (cfg.saveTarget == SaveTargetEnum::ListenOnlyForTestPurposes)
        return;
    rotate();
    Key key{market, streamType, std::string(pair)};
    auto &segment = buffers[key];
    if (segment.records && (segment.bytes + payload.size() + 32 > cfg.runtime.archiveSegmentBytes || segment.records >= cfg.runtime.archiveSegmentRecords))
        closeSegment(key, segment);
    if (!segment.records) {
        auto fileName = getBaseOfBlobFileName(AssetParams{market, streamType, {std::get<2>(key)}, {}}) + '_' + sessionId + "_w" + std::to_string(windowId) + "_p" + std::to_string(parts[key]);
        if (cfg.saveTarget == SaveTargetEnum::Backblaze)
            segment.data = "[";
        else {
            segment.output = std::make_unique<ArchiveOutput>(cfg.savePath, fileName, cfg.saveTarget != SaveTargetEnum::Json, cfg.runtime.spoolBudget);
            segment.output->write("[");
        }
        segment.firstRxNs = msg.rxEpochNs;
        segment.firstGeneration = msg.connectionGeneration;
        segment.windowId = windowId;
        segment.part = parts[key]++;
        segment.fileName = fileName;
    }
    const auto write = [&](std::string_view data) {
        if (segment.output)
            segment.output->write(data);
        else
            segment.data.append(data);
    };
    if (segment.records)
        write(",");
    auto end = payload.find_last_not_of(" \t\r\n");
    if (end == std::string_view::npos || payload[end] != '}')
        throw std::runtime_error("Invalid archive JSON object");
    write(payload.substr(0, end));
    auto ts = market == Market::Spot ? roundEpochNsToUs(msg.rxEpochNs) : roundEpochNsToMs(msg.rxEpochNs);
    write(",\"_E\":" + std::to_string(ts) + "}");
    write(payload.substr(end + 1));
    ++segment.records;
    segment.bytes += payload.size() + 32;
    segment.lastRxNs = msg.rxEpochNs;
    segment.lastGeneration = msg.connectionGeneration;
}

void ArchiveSegmentStore::closeSegment(
    const Key &key,
    Segment &segment
) {
    if (!segment.records)
        return;
    auto dir = cfg.saveTarget == SaveTargetEnum::Backblaze ? std::filesystem::path(cfg.savePath) / "spool" : std::filesystem::path(cfg.savePath);
    auto path = dir / (segment.fileName + (cfg.saveTarget == SaveTargetEnum::Json ? ".json" : ".zip"));
    std::ostringstream metadata;
    metadata << "{\"schema\":1,\"object\":" << jsonQuote(path.filename().string()) << ",\"market\":" << static_cast<int>(std::get<0>(key)) << ",\"streamType\":" << static_cast<int>(std::get<1>(key)) << ",\"pair\":" << jsonQuote(std::get<2>(key)) << ",\"windowId\":" << segment.windowId << ",\"part\":" << segment.part << ",\"records\":" << segment.records << ",\"firstRxNs\":" << segment.firstRxNs << ",\"lastRxNs\":" << segment.lastRxNs << ",\"firstGeneration\":" << segment.firstGeneration << ",\"lastGeneration\":" << segment.lastGeneration << ",\"timestampSource\":\"USER_RX\",\"timestampScope\":\"plaintext_chunk_completing_message\",\"state\":\"ENCODED_LOCAL\"}\n";
    if (cfg.saveTarget == SaveTargetEnum::Backblaze) {
        segment.data += ']';
        dataWriter.sendZippedJson(segment.data, dir.string(), segment.fileName, metadata.str());
    } else {
        segment.output->write("]");
        segment.output->finish();
        std::ofstream manifest(std::filesystem::path(cfg.savePath) / ("manifest_" + sessionId + ".jsonl"), std::ios::app);
        manifest.exceptions(std::ios::failbit | std::ios::badbit);
        manifest << metadata.str();
        manifest.flush();
    }
    segment = {};
}

void ArchiveSegmentStore::flush() {
    for (auto &[key, segment] : buffers)
        closeSegment(key, segment);
}

void ArchiveSegmentStore::rotate() {
    auto now = std::chrono::steady_clock::now();
    if (now < deadline)
        return;
    flush();
    auto duration = std::chrono::seconds(cfg.time.fileDurationSeconds);
    auto elapsed = (now - deadline) / duration + 1;
    windowId += static_cast<std::uint64_t>(elapsed);
    deadline += duration * elapsed;
    parts.clear();
}
