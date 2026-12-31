#include "cloud_storage_clients/S3Client.hpp"
#include <fstream>
#include <algorithm>


namespace {
std::string xmlValue(std::string_view text, std::string_view tag) {
    auto opening = "<" + std::string(tag) + ">";
    auto closing = "</" + std::string(tag) + ">";
    auto start = text.find(opening);
    if (start == std::string_view::npos)
        return {};
    start += opening.size();
    auto end = text.find(closing, start);
    if (end == std::string_view::npos || end == start)
        return {};
    std::string value(text.substr(start, end - start));
    for (auto [from, to] : {std::pair{"&quot;", "\""}, {"&apos;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}}) {
        std::size_t pos = 0;
        while ((pos = value.find(from, pos)) != std::string::npos) {
            value.replace(pos, std::char_traits<char>::length(from), to);
            pos += std::char_traits<char>::length(to);
        }
    }
    return value;
}
std::string xmlEscape(std::string_view value) {
    std::string result;
    for (char ch : value) {
        if (ch == '&')
            result += "&amp;";
        else if (ch == '<')
            result += "&lt;";
        else if (ch == '>')
            result += "&gt;";
        else if (ch == '"')
            result += "&quot;";
        else
            result += ch;
    }
    return result;
}
}

S3Client::S3Client(BlobConnParams params, const sCfg &cfg, const std::atomic<bool> *stopFlag):
    blobConnParams(std::move(params)),
    region(blobConnParams.region()),
    source(cfg.nonDpdkNic.address),
    caFile(cfg.caFile),
    stopFlag(stopFlag) {
    if (!region.empty() && blobConnParams.backblazeEndpointUrl->ends_with('/'))
        blobConnParams.backblazeEndpointUrl->pop_back();
}

std::expected<HttpResponse, std::string> S3Client::request(
    std::string_view method,
    const std::string &objectName,
    const std::string &query,
    std::string_view payload,
    const std::string &contentType,
    bool cleanup
) {
    const auto &params = blobConnParams;
    if (region.empty() || !params.backblazeBucketName || !params.backblazeAccessKeyId ||
        !params.backblazeSecretAccessKey)
        return std::unexpected("Incomplete Backblaze configuration");
    auto url = *params.backblazeEndpointUrl + '/' + urlEncode(*params.backblazeBucketName) + '/' +
        urlEncode(objectName) + query;
    return httpRequest(
        source,
        url,
        method,
        payload,
        {"Content-Type: " + contentType, "Expect:"},
        caFile,
        cleanup ? 5 : 120,
        *params.backblazeAccessKeyId + ':' + *params.backblazeSecretAccessKey,
        "aws:amz:" + region + ":s3",
        cleanup ? nullptr : stopFlag
    );
}

bool S3Client::uploadPayload(std::string_view payload, const std::string &objectName) {
    return uploadParts(payload.size(), objectName, [&](std::size_t count) {
        auto part = payload.substr(0, count);
        payload.remove_prefix(count);
        return part;
    });
}

bool S3Client::uploadExistingFile(const std::filesystem::path &filePath) {
    std::error_code error;
    const auto size = std::filesystem::file_size(filePath, error);
    if (error)
        return false;
    std::ifstream file(filePath, std::ios::binary);
    if (!file)
        return false;
    std::string payload;
    return uploadParts(size, filePath.filename().string(), [&](std::size_t count) -> std::string_view {
        payload.resize(count);
        if (!file.read(payload.data(), static_cast<std::streamsize>(count)))
            return {};
        return payload;
    });
}

bool S3Client::uploadParts(
    std::uintmax_t size,
    const std::string &objectName,
    const std::function<std::string_view(std::size_t)> &read
) {
    constexpr std::size_t partBytes = 8 * 1024 * 1024;
    const std::string contentType = "application/octet-stream";
    if (!size || size > 10000ULL * partBytes)
        return false;
    if (size <= partBytes) {
        auto data = read(size);
        return data.size() == size && request("PUT", objectName, "", data, contentType);
    }
    auto response = request("POST", objectName, "?uploads=", {}, contentType);
    if (!response)
        return false;
    auto uploadId = xmlValue(response->body, "UploadId");
    if (uploadId.empty())
        return false;
    auto query = "uploadId=" + urlEncode(uploadId);
    const auto abortUpload = [&] {
        request("DELETE", objectName, '?' + query, {}, contentType, true);
        return false;
    };
    std::string parts = "<CompleteMultipartUpload>";
    int partNumber = 1;
    while (size) {
        auto count = std::min<std::uintmax_t>(size, partBytes);
        auto payload = read(count);
        if (payload.size() != count)
            return abortUpload();
        auto part =
            request("PUT", objectName, "?partNumber=" + std::to_string(partNumber) + '&' + query, payload, contentType);
        if (!part || part->etag.empty())
            return abortUpload();
        parts += "<Part><PartNumber>" + std::to_string(partNumber++) + "</PartNumber><ETag>" + xmlEscape(part->etag) +
            "</ETag></Part>";
        size -= count;
    }
    parts += "</CompleteMultipartUpload>";
    auto completed = request("POST", objectName, '?' + query, parts, "application/xml");
    if (!completed || completed->body.contains("<Error") || !completed->body.contains("CompleteMultipartUploadResult"))
        return abortUpload();
    return true;
}
