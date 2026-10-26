#pragma once

#include "core/DataWriter.hpp"
#include "core/SharedRingBuffer.hpp"
#include "enums/AssetParams.hpp"
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <tuple>

class ArchiveSegmentStore {
public:
    explicit ArchiveSegmentStore(const DataSinkCfg &cfg);
    void append(
        Market market,
        StreamType streamType,
        std::string_view pair,
        const MsgRef &msg,
        std::string_view payload
    );
    void flush();
    void rotate();

private:
    struct Segment {
        std::unique_ptr<ArchiveOutput> output;
        std::string data;
        std::size_t records = 0;
        std::size_t bytes = 0;
        std::uint64_t firstRxNs = 0;
        std::uint64_t lastRxNs = 0;
        std::uint32_t firstGeneration = 0;
        std::uint32_t lastGeneration = 0;
        std::uint64_t windowId = 0;
        std::size_t part = 0;
        std::string fileName;
    };
    using Key = std::tuple<Market, StreamType, std::string>;
    void closeSegment(
        const Key &key,
        Segment &segment
    );
    DataSinkCfg cfg;
    DataWriter dataWriter;
    std::map<Key, Segment> buffers;
    std::map<Key, std::size_t> parts;
    std::string sessionId;
    std::uint64_t windowId = 0;
    std::chrono::steady_clock::time_point deadline;
};
