#pragma once

#include "enums/BlobConnParams.hpp"
#include "core/Network.hpp"
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

class S3Client {
    public:
        explicit S3Client(
            BlobConnParams blobConnParams,
            std::string caFile = {},
            const std::atomic<bool> *stopFlag = nullptr,
            std::string bucketNic = {}
        );
        void uploadExistingFile(const std::filesystem::path &filePath);
        void uploadZippedJsonedString(
            std::string_view data,
            const std::string &fileName,
            const std::string &contentType = "application/octet-stream"
        );
        void uploadPayload(
            std::string_view payload,
            const std::string &objectName,
            const std::string &contentType = "application/octet-stream"
        );
        void stop() {
        }

    private:
        void uploadParts(
            std::uintmax_t size,
            const std::string &objectName,
            const std::string &contentType,
            const std::function<std::string_view(std::size_t)> &read
        );
        HttpResponse request(
            std::string_view method,
            const std::string &objectName,
            const std::string &query,
            std::string_view payload,
            const std::string &contentType,
            bool cleanup = false
        );
        BlobConnParams blobConnParams;
        std::string region;
        std::string service = "s3";
        std::string host;
        std::string caFile;
        std::string bucketNic;
        const std::atomic<bool> *stopFlag;
};
