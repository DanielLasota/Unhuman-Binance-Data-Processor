#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>


struct BlobConnParams {
        std::optional<std::string> backblazeAccessKeyId{};
        std::optional<std::string> backblazeSecretAccessKey{};
        std::optional<std::string> backblazeEndpointUrl{};
        std::optional<std::string> backblazeBucketName{};

        [[nodiscard]] std::expected<void, std::string> loadEnvFile(const std::filesystem::path &path);
        void loadEnvironment();
        [[nodiscard]] std::string region() const;
};
