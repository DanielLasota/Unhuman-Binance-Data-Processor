#include "enums/BlobConnParams.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <cstdlib>
#include <string_view>


namespace {
std::string_view trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}
}


std::expected<void, std::string> BlobConnParams::loadEnvFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return std::unexpected("Cannot open blobConnParamsEnv");
    std::string line;
    std::size_t lineNumber = 0;
    while (std::getline(file, line)) {
        ++lineNumber;
        std::string_view text = line;
        if (lineNumber == 1 && text.starts_with("\xEF\xBB\xBF"))
            text.remove_prefix(3);
        text = trim(text);
        if (text.empty() || text.starts_with('#'))
            continue;
        if (text.starts_with("export ") || text.starts_with("export\t"))
            text = trim(text.substr(6));
        const auto separator = text.find('=');
        auto invalidLine = [&] {
            return std::unexpected("Invalid blobConnParamsEnv assignment at line " + std::to_string(lineNumber));
        };
        if (separator == std::string_view::npos || text.contains('\0'))
            return invalidLine();
        const auto name = trim(text.substr(0, separator));
        if (name.empty() || !(std::isalpha(static_cast<unsigned char>(name.front())) || name.front() == '_') ||
            !std::ranges::all_of(name, [](unsigned char ch) {
                return std::isalnum(ch) || ch == '_';
            }))
            return invalidLine();
        auto value = trim(text.substr(separator + 1));
        if (value.starts_with('\'') || value.starts_with('"')) {
            const auto closing = value.find(value.front(), 1);
            if (closing == std::string_view::npos)
                return invalidLine();
            const auto suffix = trim(value.substr(closing + 1));
            if (!suffix.empty() && !suffix.starts_with('#'))
                return invalidLine();
            value = value.substr(1, closing - 1);
        } else if (value.starts_with('#')) {
            value = {};
        } else {
            const auto comment = std::min(value.find(" #"), value.find("\t#"));
            value = trim(value.substr(0, comment));
        }
        if (name == "BACKBLAZE_ACCESS_KEY_ID")
            backblazeAccessKeyId = value;
        else if (name == "BACKBLAZE_SECRET_ACCESS_KEY")
            backblazeSecretAccessKey = value;
        else if (name == "BACKBLAZE_ENDPOINT_URL")
            backblazeEndpointUrl = value;
        else if (name == "BACKBLAZE_BUCKET_NAME")
            backblazeBucketName = value;
    }
    if (file.bad())
        return std::unexpected("Cannot read blobConnParamsEnv");
    return {};
}

void BlobConnParams::loadEnvironment() {
    auto load = [](std::optional<std::string> &value, const char *name) {
        if (value)
            return;
        if (const char *text = std::getenv(name))
            value = text;
    };
    load(backblazeAccessKeyId, "BACKBLAZE_ACCESS_KEY_ID");
    load(backblazeSecretAccessKey, "BACKBLAZE_SECRET_ACCESS_KEY");
    load(backblazeEndpointUrl, "BACKBLAZE_ENDPOINT_URL");
    load(backblazeBucketName, "BACKBLAZE_BUCKET_NAME");
}

std::string BlobConnParams::region() const {
    if (!backblazeEndpointUrl)
        return {};
    constexpr std::string_view prefix = "https://s3.";
    constexpr std::string_view suffix = ".backblazeb2.com";
    std::string_view host = *backblazeEndpointUrl;
    if (host.ends_with('/'))
        host.remove_suffix(1);
    if (!host.starts_with(prefix) || !host.ends_with(suffix) || host.size() <= prefix.size() + suffix.size())
        return {};
    host.remove_prefix(prefix.size());
    host.remove_suffix(suffix.size());
    if (host.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz-") != host.npos)
        return {};
    return std::string(host);
}
