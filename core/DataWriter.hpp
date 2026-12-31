#pragma once

#include "cloud_storage_clients/S3Client.hpp"
#include "enums/DataSinkCfg.hpp"


class DataWriter {
    public:
        explicit DataWriter(const DataSinkCfg &cfg);
        [[nodiscard]] bool saveData(std::string_view data, const std::string &dir, const std::string &fName);
        [[nodiscard]] bool uploadExistingFile(const std::filesystem::path &filePath, const std::atomic<bool> &stopFlag);

    private:
        const DataSinkCfg &cfg;
        std::optional<S3Client> s3Client;
};
