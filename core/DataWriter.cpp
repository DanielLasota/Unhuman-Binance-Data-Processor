#include "core/DataWriter.hpp"
#include "core/ZipWriter.hpp"
#include "utils/Runtime.hpp"
#include <fstream>
#include <iostream>
#include <thread>


namespace {
bool publish(const std::filesystem::path &dir, const std::string &name, std::string_view data, SaveTargetEnum target) {
    const auto path = dir / (name + (target == SaveTargetEnum::Json ? ".json" : ".zip"));
    const auto part = path.string() + ".part";
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    if (error || std::filesystem::exists(path, error) || error)
        return false;
    std::ofstream file(part, std::ios::out | std::ios::binary | std::ios::noreplace);
    if (!file)
        return false;
    const auto write = [&](std::string_view bytes) {
        return static_cast<bool>(file.write(bytes.data(), static_cast<std::streamsize>(bytes.size())));
    };
    if (target == SaveTargetEnum::Zip) {
        ZipWriter archive(name + ".json", write);
        if (!archive.write(data) || !archive.finish())
            return false;
    } else if (!write(data))
        return false;
    file.flush();
    file.close();
    if (!file)
        return false;
    std::filesystem::create_hard_link(part, path, error);
    return !error && std::filesystem::remove(part, error);
}
}

DataWriter::DataWriter(const DataSinkCfg &cfg):
    cfg(cfg) {
    if (cfg.saveTarget == SaveTargetEnum::Backblaze && cfg.blobConnParams)
        s3Client.emplace(*cfg.blobConnParams, cfg.sCfg);
}

bool DataWriter::saveData(std::string_view data, const std::string &dir, const std::string &fName) {
    if (fName.empty() || fName.find_first_of("/\\") != std::string::npos || fName.contains('\0'))
        return false;
    if (cfg.saveTarget == SaveTargetEnum::Json || cfg.saveTarget == SaveTargetEnum::Zip)
        return publish(dir, fName, data, cfg.saveTarget);
    if (!s3Client)
        return false;
    std::string payload;
    ZipWriter archive(fName + ".json", [&](std::string_view bytes) {
        payload.append(bytes);
        return true;
    });
    if (!archive.write(data) || !archive.finish())
        return false;
    for (int attempt = 1; attempt <= 5; ++attempt) {
        if (s3Client->uploadPayload(payload, fName + ".zip"))
            return true;
        std::cout << "Upload failed, attempt " << attempt << "/5\n";
        if (attempt < 5)
            std::this_thread::sleep_for(std::chrono::seconds(cfg.sCfg.uploadRetryIntervalS));
    }
    if (!publish(dir, fName, payload, SaveTargetEnum::Backblaze))
        return false;
    std::cout << "Upload retries exhausted, ZIP saved for EmergencySender\n";
    return true;
}

bool DataWriter::uploadExistingFile(const std::filesystem::path &filePath, const std::atomic<bool> &stopFlag) {
    if (!cfg.blobConnParams)
        return false;
    S3Client recovery(*cfg.blobConnParams, cfg.sCfg, &stopFlag);
    for (int attempt = 1; attempt <= 5 && !stopFlag.load(std::memory_order_acquire); ++attempt) {
        if (recovery.uploadExistingFile(filePath))
            return true;
        std::cout << "Archive upload failed, attempt " << attempt << "/5, local ZIP retained\n";
        if (attempt < 5 && !sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.sCfg.uploadRetryIntervalS)))
            return false;
    }
    return false;
}
