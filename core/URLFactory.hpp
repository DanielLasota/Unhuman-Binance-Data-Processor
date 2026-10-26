#pragma once

#include "enums/AssetParams.hpp"

#include <optional>
#include <string>

class URLFactory {
public:
    static std::string getDifferenceDepthSnapshotUrl(
        const AssetParams &ap,
        std::optional<int> limit = std::nullopt
    );
    static std::string getStreamUrl(const AssetParams &ap);
};
