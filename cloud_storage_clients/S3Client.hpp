#pragma once

#include "core/Network.hpp"
#include "enums/BlobConnParams.hpp"
#include "enums/sCfg.hpp"
#include <filesystem>
#include <functional>


class S3Client {
    public:
        S3Client(BlobConnParams params, const sCfg &cfg, const std::atomic<bool> *stopFlag = nullptr);
        [[nodiscard]] bool uploadExistingFile(const std::filesystem::path &filePath);
        [[nodiscard]] bool uploadPayload(std::string_view payload, const std::string &objectName);

    private:
        bool uploadParts(
            std::uintmax_t size,
            const std::string &objectName,
            const std::function<std::string_view(std::size_t)> &read
        );
        std::expected<HttpResponse, std::string> request(
            std::string_view method,
            const std::string &objectName,
            const std::string &query,
            std::string_view payload,
            const std::string &contentType,
            bool cleanup = false
        );
        BlobConnParams blobConnParams;
        std::string region;
        std::string source;
        std::string caFile;
        const std::atomic<bool> *stopFlag;
};
