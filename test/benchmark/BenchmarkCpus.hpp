#pragma once

#include <simdjson.h>
#include <stdexcept>
#include <utility>


inline int benchmarkCpu(const char *role) {
    static simdjson::dom::parser parser;
    static const auto config = parser.load(benchmarkDir "/BenchmarkCpus.json").value();
    const auto cpu = config[role].get_int64().value();
    if (cpu < 0 || !std::in_range<int>(cpu))
        throw std::invalid_argument(role);
    return static_cast<int>(cpu);
}
