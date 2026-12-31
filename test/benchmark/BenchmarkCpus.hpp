#pragma once

#include <simdjson.h>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <utility>


[[noreturn]] inline void benchmarkFailure(std::string_view reason) {
    std::cout << "Benchmark failed (" << reason << ")\n" << std::flush;
    std::exit(EXIT_FAILURE);
}

inline int benchmarkCpu(const char *role) {
    static simdjson::dom::parser parser;
    static const auto config = parser.load(benchmarkDir "/BenchmarkCpus.json");
    std::int64_t cpu{};
    if (config[role].get_int64().get(cpu) || cpu < 0 || !std::in_range<int>(cpu))
        benchmarkFailure(role);
    return static_cast<int>(cpu);
}
