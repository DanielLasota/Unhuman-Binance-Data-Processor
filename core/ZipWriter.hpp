#pragma once

#include <zlib.h>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>


class ZipWriter {
    public:
        using Output = std::function<bool(std::string_view)>;
        ZipWriter(std::string fileName, Output output);
        ~ZipWriter();
        ZipWriter(const ZipWriter &) = delete;
        ZipWriter &operator=(const ZipWriter &) = delete;
        [[nodiscard]] bool write(std::string_view data);
        [[nodiscard]] bool finish();

    private:
        void emit(std::string_view data);
        void number(std::uint64_t value, int bytes);
        void compress(int flush);
        std::string fileName;
        Output output;
        z_stream stream{};
        std::array<char, 32768> buffer;
        std::uint64_t position = 0;
        std::uint64_t dataStart = 0;
        std::uint64_t rawBytes = 0;
        std::uint32_t crc = 0;
        bool failed = false;
        bool finished = false;
        bool initialized = false;
};
