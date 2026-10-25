#pragma once

#include <optional>
#include <string>

struct BlobConnParams {
  std::optional<std::string> backblazeAccessKeyId{};
  std::optional<std::string> backblazeSecretAccessKey{};
  std::optional<std::string> backblazeEndpointUrl{};
  std::optional<std::string> backblazeBucketName{};
};
