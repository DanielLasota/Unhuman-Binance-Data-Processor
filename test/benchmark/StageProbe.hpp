#pragma once

#include "utils/Runtime.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <unistd.h>


namespace StageProbe {
using Row = std::array<std::uint64_t, 8>;

struct Samples {
        const char *name;
        std::size_t count{};
        static constexpr std::size_t capacity = 262144;
        std::unique_ptr<Row[]> data;

        void prepare() {
            data = std::make_unique_for_overwrite<Row[]>(capacity);
            for (std::size_t i = 0; i < capacity; i += 64)
                data[i][0] = 1;
        }

        void add(Row values) {
            if (count < capacity)
                data[count] = values;
            ++count;
        }

        ~Samples() {
            if (!count)
                return;
            if (count > capacity)
                std::abort();
            std::ofstream output(
                "probe-" + std::to_string(getpid()) + "-" + name + ".bin",
                std::ios::out | std::ios::binary | std::ios::noreplace
            );
            output.write(reinterpret_cast<const char *>(data.get()), count * sizeof(Row));
            output.close();
            if (!output)
                std::abort();
        }
};

inline Samples messages{"messages", 0, {}}, consumer{"consumer", 0, {}}, generated{"generated", 0, {}},
    accepted{"accepted", 0, {}}, polled{"polled", 0, {}};
inline unsigned client = 8;
inline std::array<std::uint64_t, 4096> arrivals{};
inline std::uint64_t tcpNs{}, tlsNs{}, payloadNs{}, beforePublish{}, lastStamp{}, firstData{}, lastData{}, ping{};
inline std::uint32_t ackNumber{};

inline void begin(unsigned slot) {
    client = slot;
    messages.prepare();
    generated.prepare();
}

inline void receive(std::size_t index, std::uint32_t next) {
    const auto now = epochNs();
    arrivals[index % arrivals.size()] = now;
    lastData = now;
    if (!firstData)
        firstData = now;
    ackNumber = next;
}

inline void outgoing(const unsigned char *bytes, std::size_t size, std::uint64_t &ns) {
    ns = 0;
    if (client == 8 || size < 54 || bytes[14] != 0x45 || bytes[23] != 6 || !(bytes[47] & 16))
        return;
    const std::uint32_t ack = (std::uint32_t(bytes[42]) << 24) | (bytes[43] << 16) | (bytes[44] << 8) | bytes[45];
    const bool fresh = firstData && ack == ackNumber;
    const bool control = ping && size > 34u + (bytes[46] >> 4) * 4u;
    if (!fresh && !control)
        return;
    ns = epochNs();
    generated.add({client, ns, fresh ? firstData : 0, fresh ? lastData : 0, control ? ping : 0, ack});
    if (fresh)
        firstData = 0;
    if (control)
        ping = 0;
}

inline void published(std::uint64_t ns, std::size_t size) {
    const auto now = epochNs();
    messages.add({client, ns, size, ns == lastStamp ? tcpNs : 0, tlsNs, payloadNs, beforePublish, now});
}

inline std::uint64_t field(std::string_view message, std::string_view key) {
    const auto pos = message.find(key);
    if (pos == message.npos)
        return 0;
    std::uint64_t value{};
    std::from_chars(message.data() + pos + key.size(), message.data() + message.size(), value);
    return value;
}

inline void consumed(unsigned slot, std::uint64_t ns, std::string_view message, bool live) {
    const auto now = epochNs();
    const auto event = live ? field(message, R"("E":)") : 0;
    const auto id = live ? field(message, slot & 2 ? R"("u":)" : R"("t":)") : 0;
    Row row{slot, ns, message.size(), now, event, id};
    constexpr std::string_view prefix = R"("stream":")";
    if (live) {
        const auto start = message.find(prefix);
        if (start != message.npos) {
            const auto name = message.substr(start + prefix.size());
            const auto length = name.find('@');
            if (length <= 16)
                std::memcpy(row.data() + 6, name.data(), length);
        }
    }
    consumer.add(row);
}
}
