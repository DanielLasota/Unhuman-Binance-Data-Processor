#pragma once

#include "cloud_storage_clients/S3Client.hpp"
#include "core/ZipWriter.hpp"
#include "core/SpoolBudget.hpp"
#include "enums/DataSinkCfg.hpp"
#include <filesystem>
#include <fstream>
#include <memory>

class ArchiveOutput {
public:
    ArchiveOutput(
        const std::filesystem::path &dir,
        const std::string &fName,
        bool compressed,
        std::shared_ptr<SpoolBudget> spoolBudget = {},
        std::string extension = {}
    );
    ~ArchiveOutput();
    void write(std::string_view data);
    std::filesystem::path finish();

private:
    std::filesystem::path filePath;
    std::filesystem::path temporaryPath;
    std::ofstream file;
    std::unique_ptr<ZipWriter> archive;
    bool finished = false;
    std::shared_ptr<SpoolBudget> spoolBudget;
    void writeBytes(std::string_view bytes);
};

class DataWriter {
public:
    explicit DataWriter(const DataSinkCfg &cfg);
    void saveData(
        std::string_view data,
        const std::string &dir,
        const std::string &fName
    );
    void writeToJson(
        std::string_view data,
        const std::string &dir,
        const std::string &fName
    );
    void writeToZip(
        std::string_view data,
        const std::string &dir,
        const std::string &fName
    );
    void sendZippedJson(
        std::string_view data,
        const std::string &dir,
        const std::string &fName,
        std::string_view metadata = {}
    );
    bool uploadExistingFile(
        const std::filesystem::path &filePath,
        const std::atomic<bool> *stopFlag = nullptr
    );
    void stop();

private:
    DataSinkCfg cfg;
    std::unique_ptr<S3Client> client;
};
