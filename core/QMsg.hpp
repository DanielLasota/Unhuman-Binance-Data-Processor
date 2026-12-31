#pragma once

#include <cstdint>
#include <string>


enum class Admission {
    Accepted,
    Ignored,
    Invalid
};

struct QMsg {
        std::string msg;
        std::uint64_t ts;

        static constexpr std::size_t charge(std::size_t size) {
            return size + sizeof(QMsg) + 64;
        }
};
