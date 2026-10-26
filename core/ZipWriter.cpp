#include "core/ZipWriter.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

ZipWriter::ZipWriter(
    std::string fileName,
    Output output
)
    : fileName(std::move(fileName)),
      output(std::move(output)) {
    if (this->fileName.size() > 65535)
        throw std::invalid_argument("ZIP filename too long");
    if (deflateInit2(&stream, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        throw std::runtime_error("Cannot initialize DEFLATE");
    initialized = true;
    try {
        number(0x04034b50, 4);
        number(45, 2);
        number(0x808, 2);
        number(8, 2);
        number(0, 2);
        number(33, 2);
        number(0, 4);
        number(0xffffffff, 4);
        number(0xffffffff, 4);
        number(this->fileName.size(), 2);
        number(20, 2);
        emit(this->fileName);
        number(1, 2);
        number(16, 2);
        number(0, 8);
        number(0, 8);
        dataStart = position;
    } catch (...) {
        deflateEnd(&stream);
        initialized = false;
        throw;
    }
}

ZipWriter::~ZipWriter() {
    if (initialized)
        deflateEnd(&stream);
}
void ZipWriter::emit(
    std::string_view data
) {
    output(data);
    position += data.size();
}
void ZipWriter::number(
    std::uint64_t value,
    int bytes
) {
    std::array<char, 8> data;
    for (int i = 0; i < bytes; ++i)
        data[i] = static_cast<char>((value >> (i * 8)) & 255);
    emit({data.data(), static_cast<std::size_t>(bytes)});
}
void ZipWriter::compress(
    int flush
) {
    int result;
    do {
        stream.next_out = reinterpret_cast<Bytef *>(buffer.data());
        stream.avail_out = static_cast<uInt>(buffer.size());
        result = deflate(&stream, flush);
        if (result != Z_OK && result != Z_STREAM_END)
            throw std::runtime_error("DEFLATE failed");
        emit({buffer.data(), buffer.size() - stream.avail_out});
    } while (stream.avail_in || (flush == Z_FINISH && result != Z_STREAM_END));
}
void ZipWriter::write(
    std::string_view data
) {
    if (finished)
        throw std::logic_error("ZIP already finalized");
    while (!data.empty()) {
        auto count = static_cast<uInt>(std::min<std::size_t>(data.size(), 1024 * 1024));
        crc = static_cast<std::uint32_t>(crc32(crc, reinterpret_cast<const Bytef *>(data.data()), count));
        rawBytes += count;
        stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
        stream.avail_in = count;
        compress(Z_NO_FLUSH);
        data.remove_prefix(count);
    }
}
void ZipWriter::finish() {
    if (finished)
        return;
    stream.next_in = nullptr;
    stream.avail_in = 0;
    compress(Z_FINISH);
    auto compressedBytes = position - dataStart;
    number(0x08074b50, 4);
    number(crc, 4);
    number(compressedBytes, 8);
    number(rawBytes, 8);
    auto centralOffset = position;
    number(0x02014b50, 4);
    number(45, 2);
    number(45, 2);
    number(0x808, 2);
    number(8, 2);
    number(0, 2);
    number(33, 2);
    number(crc, 4);
    number(0xffffffff, 4);
    number(0xffffffff, 4);
    number(fileName.size(), 2);
    number(28, 2);
    number(0, 2);
    number(0, 2);
    number(0, 2);
    number(0, 4);
    number(0xffffffff, 4);
    emit(fileName);
    number(1, 2);
    number(24, 2);
    number(rawBytes, 8);
    number(compressedBytes, 8);
    number(0, 8);
    auto centralBytes = position - centralOffset;
    auto zip64Offset = position;
    number(0x06064b50, 4);
    number(44, 8);
    number(45, 2);
    number(45, 2);
    number(0, 4);
    number(0, 4);
    number(1, 8);
    number(1, 8);
    number(centralBytes, 8);
    number(centralOffset, 8);
    number(0x07064b50, 4);
    number(0, 4);
    number(zip64Offset, 8);
    number(1, 4);
    number(0x06054b50, 4);
    number(0, 2);
    number(0, 2);
    number(0xffff, 2);
    number(0xffff, 2);
    number(0xffffffff, 4);
    number(0xffffffff, 4);
    number(0, 2);
    finished = true;
}
