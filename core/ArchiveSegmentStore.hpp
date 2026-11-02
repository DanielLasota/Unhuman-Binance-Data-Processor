#pragma once

#include "core/DataWriter.hpp"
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
            std::string_view payload,
            std::size_t bytes
        );
        void flush();
        void rotate();

    private:
        struct Segment {
                std::unique_ptr<ArchiveOutput> output;
                std::string data;
                std::size_t records = 0;
                std::size_t bytes = 0;
                std::string fileName;
        };
        using Key = std::tuple<Market, StreamType, std::string>;
        void closeSegment(Segment &segment);
        DataSinkCfg cfg;
        DataWriter dataWriter;
        std::map<Key, Segment> buffers;
        std::chrono::steady_clock::time_point deadline;
};
