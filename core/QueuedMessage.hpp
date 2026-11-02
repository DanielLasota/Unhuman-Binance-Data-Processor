#pragma once

#include <cstdint>
#include <string_view>

struct QueuedMessage {
        std::string_view msg;
        std::uint64_t ts;
};
