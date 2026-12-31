#pragma once

#include "enums/BlobConnParams.hpp"
#include "enums/InstrumentMatrix.hpp"
#include "enums/SaveTargetEnum.hpp"
#include "enums/TimeCfg.hpp"
#include "enums/sCfg.hpp"

#include <expected>
#include <optional>
#include <string>


struct DataSinkCfg {
        InstrumentMatrix instruments{};
        TimeCfg time{};
        SaveTargetEnum saveTarget{};
        std::optional<BlobConnParams> blobConnParams{};
        sCfg sCfg{};
        std::string sourcePath{};

        [[nodiscard]] std::expected<void, std::string> validate();
        [[nodiscard]] std::string prettyPrint() const;
        static std::expected<DataSinkCfg, std::string> fromFile(const std::string &path);
};
