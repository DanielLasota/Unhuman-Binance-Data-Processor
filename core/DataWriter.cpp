#include "core/DataWriter.hpp"
#include "utils/Runtime.hpp"
#include <thread>

ArchiveOutput::ArchiveOutput(
    const std::filesystem::path &dir,
    const std::string &fName,
    bool compressed,
    std::shared_ptr<SpoolBudget> spoolBudget,
    std::string extension
)
    : filePath(dir / (fName + (extension.empty() ? (compressed ? ".zip" : ".json") : extension))),
      temporaryPath(filePath.string() + ".part"),
      spoolBudget(std::move(spoolBudget)) {
    if (fName.empty() || fName.find_first_of("/\\") != std::string::npos)
        throw std::invalid_argument("Invalid archive filename");
    std::filesystem::create_directories(dir);
    if (std::filesystem::exists(filePath))
        throw std::runtime_error("Archive already exists");
    file.open(temporaryPath, std::ios::out | std::ios::binary | std::ios::noreplace);
    if (!file)
        throw std::runtime_error("Cannot create archive exclusively");
    file.exceptions(std::ios::badbit | std::ios::failbit);
    if (compressed)
        archive = std::make_unique<ZipWriter>(fName + ".json", [this](std::string_view bytes) {
            writeBytes(bytes);
        });
}

ArchiveOutput::~ArchiveOutput() = default;
void ArchiveOutput::writeBytes(
    std::string_view bytes
) {
    if (spoolBudget)
        spoolBudget->reserve(bytes.size());
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}
void ArchiveOutput::write(
    std::string_view data
) {
    if (finished)
        throw std::logic_error("Archive already closed");
    if (archive)
        archive->write(data);
    else
        writeBytes(data);
}
std::filesystem::path ArchiveOutput::finish() {
    if (finished)
        return filePath;
    if (archive)
        archive->finish();
    file.flush();
    file.close();
    std::filesystem::create_hard_link(temporaryPath, filePath);
    std::filesystem::remove(temporaryPath);
    finished = true;
    return filePath;
}

DataWriter::DataWriter(
    const DataSinkCfg &cfg
)
    : cfg(cfg) {
    if (cfg.saveTarget == SaveTargetEnum::Backblaze)
        client = std::make_unique<S3Client>(cfg.blobConnParams.value_or(BlobConnParams{}), cfg.runtime.caFile);
}
void DataWriter::saveData(
    std::string_view data,
    const std::string &dir,
    const std::string &fName
) {
    switch (cfg.saveTarget) {
        case SaveTargetEnum::Json:
            writeToJson(data, dir, fName);
            break;
        case SaveTargetEnum::Zip:
            writeToZip(data, dir, fName);
            break;
        case SaveTargetEnum::Backblaze:
            sendZippedJson(data, dir, fName);
            break;
        default:
            throw std::invalid_argument("Unsupported save target");
    }
}
void DataWriter::writeToJson(
    std::string_view data,
    const std::string &dir,
    const std::string &fName
) {
    ArchiveOutput file(dir, fName, false, cfg.runtime.spoolBudget);
    file.write(data);
    file.finish();
}
void DataWriter::writeToZip(
    std::string_view data,
    const std::string &dir,
    const std::string &fName
) {
    ArchiveOutput archive(dir, fName, true, cfg.runtime.spoolBudget);
    archive.write(data);
    archive.finish();
}
void DataWriter::sendZippedJson(
    std::string_view data,
    const std::string &dir,
    const std::string &fName,
    std::string_view metadata
) {
    if (!client)
        throw std::logic_error("Backblaze client is not configured");
    if (fName.empty() || fName.find_first_of("/\\") != std::string::npos)
        throw std::invalid_argument("Invalid archive filename");
    std::string payload;
    {
        ZipWriter archive(fName + ".json", [&](std::string_view bytes) {
            payload.append(bytes);
        });
        archive.write(data);
        archive.finish();
    }
    constexpr int maxRetries = 5;
    bool uploaded = false;
    for (int attempt = 1; attempt <= maxRetries; ++attempt) {
        try {
            if (!uploaded) {
                client->uploadPayload(payload, fName + ".zip");
                uploaded = true;
            }
            if (!metadata.empty())
                client->uploadPayload(metadata, fName + ".manifest.json", "application/json");
            return;
        } catch (const std::exception &) {
            logMessage("Upload failed, attempt " + std::to_string(attempt) + '/' + std::to_string(maxRetries), LogLevel::Warning, "_data_writer");
            if (attempt < maxRetries)
                std::this_thread::sleep_for(std::chrono::seconds(cfg.runtime.retryDelaySeconds));
        }
    }
    if (!metadata.empty()) {
        ArchiveOutput sidecar(dir, fName + ".manifest", false, cfg.runtime.spoolBudget);
        sidecar.write(metadata);
        sidecar.finish();
    }
    ArchiveOutput archive(dir, fName, false, cfg.runtime.spoolBudget, ".zip");
    archive.write(payload);
    archive.finish();
    logMessage("Upload retries exhausted; ZIP saved for EmergencySender", LogLevel::Warning, "_data_writer");
}
bool DataWriter::uploadExistingFile(
    const std::filesystem::path &filePath,
    const std::atomic<bool> *stopFlag
) {
    S3Client uploadClient(cfg.blobConnParams.value_or(BlobConnParams{}), cfg.runtime.caFile, stopFlag);
    for (int attempt = 1; attempt <= 5; ++attempt) {
        if (stopFlag && stopFlag->load(std::memory_order_acquire))
            return false;
        try {
            uploadClient.uploadExistingFile(filePath);
            return true;
        } catch (const std::exception &) {
            logMessage("Archive upload failed, attempt " + std::to_string(attempt) + "/5; local ZIP retained", LogLevel::Warning, "_data_writer");
            if (attempt < 5) {
                if (stopFlag)
                    sleepWithFlagCheck(*stopFlag, std::chrono::seconds(cfg.runtime.retryDelaySeconds));
                else
                    std::this_thread::sleep_for(std::chrono::seconds(cfg.runtime.retryDelaySeconds));
            }
        }
    }
    return false;
}
void DataWriter::stop() {
    if (client)
        client->stop();
}
