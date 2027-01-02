#include "cloud_storage_clients/S3Client.hpp"
#include "core/ZipWriter.hpp"
#include <fstream>
#include <regex>
#include <stdexcept>

namespace {
std::string xmlValue(std::string_view text, std::string_view tag) {
    auto opening = "<" + std::string(tag) + ">";
    auto closing = "</" + std::string(tag) + ">";
    auto start = text.find(opening);
    if (start == std::string_view::npos)
        throw std::runtime_error("Missing multipart response field");
    start += opening.size();
    auto end = text.find(closing, start);
    if (end == std::string_view::npos || end == start)
        throw std::runtime_error("Invalid multipart response field");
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

S3Client::S3Client(
    BlobConnParams blobConnParams,
    std::string caFile,
    const std::atomic<bool> *stopFlag,
    std::string bucketNic
):
    blobConnParams(std::move(blobConnParams)),
    caFile(std::move(caFile)),
    bucketNic(std::move(bucketNic)),
    stopFlag(stopFlag) {
    this->blobConnParams.loadEnvironment();
    const auto &p = this->blobConnParams;
    if (!p.backblazeAccessKeyId || !p.backblazeSecretAccessKey || !p.backblazeEndpointUrl || !p.backblazeBucketName)
        throw std::invalid_argument("Missing Backblaze settings");
    std::smatch regionMatch;
    std::regex regionPattern(R"(^https://s3\.([^.]+)\.backblazeb2\.com/?$)");
    if (std::regex_match(*p.backblazeEndpointUrl, regionMatch, regionPattern))
        region = regionMatch[1].str();
    else if (std::regex_match(*p.backblazeEndpointUrl, std::regex(R"(^http://127\.0\.0\.1:[0-9]{1,5}/?$)")))
        region = "test-region";
    else
        throw std::invalid_argument("Region not found in Backblaze endpoint URL");
    host = "s3." + region + ".backblazeb2.com";
    while (this->blobConnParams.backblazeEndpointUrl->ends_with('/'))
        this->blobConnParams.backblazeEndpointUrl->pop_back();
}

HttpResponse S3Client::request(
    std::string_view method,
    const std::string &objectName,
    const std::string &query,
    std::string_view payload,
    const std::string &contentType,
    bool cleanup
) {
    auto url = *blobConnParams.backblazeEndpointUrl + '/' + urlEncode(*blobConnParams.backblazeBucketName) + '/' +
        urlEncode(objectName) + query;
    return httpRequest(
        url,
        method,
        payload,
        {"Content-Type: " + contentType, "Expect:"},
        caFile,
        cleanup ? 5 : 120,
        *blobConnParams.backblazeAccessKeyId + ':' + *blobConnParams.backblazeSecretAccessKey,
        "aws:amz:" + region + ':' + service,
        cleanup ? nullptr : stopFlag,
        bucketNic
    );
}

void S3Client::uploadPayload(std::string_view payload, const std::string &objectName, const std::string &contentType) {
    uploadParts(payload.size(), objectName, contentType, [&](std::size_t count) {
        auto part = payload.substr(0, count);
        payload.remove_prefix(count);
        return part;
    });
}

void S3Client::uploadExistingFile(const std::filesystem::path &filePath) {
    auto size = std::filesystem::file_size(filePath);
    auto objectName = filePath.filename().string();
    std::ifstream file(filePath, std::ios::binary);
    if (!file)
        throw std::runtime_error("Cannot open archive for upload");
    std::string payload;
    uploadParts(size, objectName, "application/octet-stream", [&](std::size_t count) -> std::string_view {
        payload.resize(count);
        if (!file.read(payload.data(), static_cast<std::streamsize>(count)))
            throw std::runtime_error("Cannot read archive for upload");
        return payload;
    });
}

void S3Client::uploadParts(
    std::uintmax_t size,
    const std::string &objectName,
    const std::string &contentType,
    const std::function<std::string_view(std::size_t)> &read
) {
    constexpr std::size_t partBytes = 8 * 1024 * 1024;
    if (size <= partBytes) {
        request("PUT", objectName, "", read(static_cast<std::size_t>(size)), contentType);
        return;
    }
    if ((size + partBytes - 1) / partBytes > 10000)
        throw std::runtime_error("Archive exceeds multipart part limit");
    auto response = request("POST", objectName, "?uploads=", {}, contentType);
    auto uploadId = xmlValue(response.body, "UploadId");
    auto query = "uploadId=" + urlEncode(uploadId);
    try {
        std::string parts = "<CompleteMultipartUpload>";
        std::uintmax_t remaining = size;
        int partNumber = 1;
        while (remaining) {
            auto payload = read(static_cast<std::size_t>(std::min<std::uintmax_t>(remaining, partBytes)));
            auto part = request(
                "PUT",
                objectName,
                "?partNumber=" + std::to_string(partNumber) + '&' + query,
                payload,
                contentType
            );
            if (part.etag.empty())
                throw std::runtime_error("Missing multipart ETag");
            parts += "<Part><PartNumber>" + std::to_string(partNumber++) + "</PartNumber><ETag>" +
                xmlEscape(part.etag) + "</ETag></Part>";
            remaining -= payload.size();
        }
        parts += "</CompleteMultipartUpload>";
        auto completed = request("POST", objectName, '?' + query, parts, "application/xml");
        if (completed.body.find("<Error") != std::string::npos ||
            completed.body.find("CompleteMultipartUploadResult") == std::string::npos)
            throw std::runtime_error("Multipart commit failed");
    } catch (...) {
        try {
            request("DELETE", objectName, '?' + query, {}, "application/octet-stream", true);
        } catch (...) {
        }
        throw;
    }
}

void S3Client::uploadZippedJsonedString(
    std::string_view data,
    const std::string &fileName,
    const std::string &contentType
) {
    std::string payload;
    ZipWriter archive(fileName + ".json", [&](std::string_view bytes) {
        payload.append(bytes);
    });
    archive.write(data);
    archive.finish();
    uploadPayload(payload, fileName + ".zip", contentType);
}
