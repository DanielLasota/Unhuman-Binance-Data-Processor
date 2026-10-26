#include "core/ArchiveSegmentStore.hpp"
#include "utils/FileUtils.hpp"
#include "utils/Runtime.hpp"

ArchiveSegmentStore::ArchiveSegmentStore(
    const DataSinkCfg &cfg
)
    : cfg(cfg),
      dataWriter(cfg),
      deadline(std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.fileDurationSeconds)) {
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
        closeSegment(segment);
    if (!segment.records) {
        auto fileName = getBaseOfBlobFileName(AssetParams{market, streamType, {std::get<2>(key)}, {}});
        if (fileName == segment.fileName)
            throw std::runtime_error("Archive filename collision within the same second");
        if (cfg.saveTarget == SaveTargetEnum::Backblaze)
            segment.data = "[";
        else {
            segment.output = std::make_unique<ArchiveOutput>(cfg.savePath, fileName, cfg.saveTarget != SaveTargetEnum::Json, cfg.runtime.spoolBudget);
            segment.output->write("[");
        }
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
}

void ArchiveSegmentStore::closeSegment(
    Segment &segment
) {
    if (!segment.records)
        return;
    if (cfg.saveTarget == SaveTargetEnum::Backblaze) {
        segment.data += ']';
        dataWriter.sendZippedJson(segment.data, (std::filesystem::path(cfg.savePath) / "spool").string(), segment.fileName);
    } else {
        segment.output->write("]");
        segment.output->finish();
    }
    auto fileName = std::move(segment.fileName);
    segment = {};
    segment.fileName = std::move(fileName);
}

void ArchiveSegmentStore::flush() {
    for (auto &[key, segment] : buffers)
        closeSegment(segment);
}

void ArchiveSegmentStore::rotate() {
    if (std::chrono::steady_clock::now() < deadline)
        return;
    flush();
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.fileDurationSeconds);
}
