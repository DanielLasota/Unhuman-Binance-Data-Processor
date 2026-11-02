#pragma once

#include <optional>
#include <string>
#include <cstdlib>

struct BlobConnParams {
        std::optional<std::string> backblazeAccessKeyId{};
        std::optional<std::string> backblazeSecretAccessKey{};
        std::optional<std::string> backblazeEndpointUrl{};
        std::optional<std::string> backblazeBucketName{};

        void loadEnvironment() {
            auto load = [](std::optional<std::string> &value, const char *name) {
                if (!value) {
                    if (const char *text = std::getenv(name))
                        value = text;
                }
            };
            load(backblazeAccessKeyId, "BACKBLAZE_ACCESS_KEY_ID");
            load(backblazeSecretAccessKey, "BACKBLAZE_SECRET_ACCESS_KEY");
            load(backblazeEndpointUrl, "BACKBLAZE_ENDPOINT_URL");
            load(backblazeBucketName, "BACKBLAZE_BUCKET_NAME");
        }
};
