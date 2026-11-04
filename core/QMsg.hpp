#pragma once

#include <cstdint>
#include <string>


struct QMsg {
    std::string msg;
    std::uint64_t ts;
};
