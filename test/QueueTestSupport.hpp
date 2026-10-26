#pragma once

#include "core/Exceptions.hpp"
#include <simdjson.h>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <deque>
#include <iomanip>
#include <iostream>
#include <map>
#include <queue>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

inline std::string formatPrettyMsgToBinanceStrFormat(
    std::string_view msg
) {
    simdjson::dom::parser parser;
    const auto data = parser.parse(msg.data(), msg.size()).value();
    return simdjson::minify(data);
}

inline std::string addFieldToJson(
    std::string_view msg,
    std::string_view fieldName,
    std::uint64_t val
) {
    return std::string(msg.substr(0, msg.size() - 1)) + ",\"" + std::string(fieldName) + "\":" + std::to_string(val) + "}";
}

inline std::string addFieldToJsonMsg(
    std::string_view msg,
    std::string_view fieldName,
    std::uint64_t val
) {
    return addFieldToJson(msg, fieldName, val);
}

inline std::string removeEventTimestampFromJson(
    std::string_view msg
) {
    simdjson::dom::parser parser;
    const auto msgDict = parser.parse(msg.data(), msg.size()).value();
    std::string correctedMessage = "{";
    for (auto field : msgDict.get_object()) {
        if (correctedMessage.size() > 1)
            correctedMessage += ',';
        correctedMessage += '"' + std::string(field.key) + "\":";
        if (field.key != "data") {
            correctedMessage += simdjson::minify(field.value);
            continue;
        }
        correctedMessage += '{';
        bool first = true;
        for (auto entry : field.value.get_object()) {
            if (entry.key == "E")
                continue;
            if (!first)
                correctedMessage += ',';
            first = false;
            correctedMessage += '"' + std::string(entry.key) + "\":" + simdjson::minify(entry.value);
        }
        correctedMessage += '}';
    }
    return correctedMessage + '}';
}

struct QueueTestCase {
    std::string_view name;
    void (*run)();
};

template <
    typename Queue,
    std::size_t size>
int runQueueTests(
    int argc,
    char **argv,
    const QueueTestCase (&tests)[size]
) {
    int failures = 0;
    int executed = 0;
    for (const auto &test : tests) {
        if (argc > 1 && test.name != argv[1])
            continue;
        ++executed;
        std::cout << test.name << std::endl;
        try {
            test.run();
        } catch (const std::exception &error) {
            ++failures;
            std::cerr << test.name << ": " << error.what() << '\n';
        }
        Queue::clearInstances();
    }
    std::cout << executed << " tests, " << failures << " failures\n";
    return executed == 0 || failures != 0 ? 1 : 0;
}
