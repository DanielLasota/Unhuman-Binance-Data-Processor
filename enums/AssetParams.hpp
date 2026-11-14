#pragma once

#include "enums/Market.hpp"
#include "enums/StreamType.hpp"

#include <optional>
#include <string>
#include <vector>

struct AssetParams {
        Market market = Market::Unknown;
        StreamType streamType = StreamType::Unknown;
        std::vector<std::string> pairs{};
        std::optional<std::string> date{};
};
