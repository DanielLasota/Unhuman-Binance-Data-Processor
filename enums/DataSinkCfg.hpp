#pragma once

#include "enums/BlobConnParams.hpp"
#include "enums/InstrumentMatrix.hpp"
#include "enums/SaveTargetEnum.hpp"
#include "enums/TimeCfg.hpp"
#include "enums/RuntimeCfg.hpp"

#include <optional>
#include <string>

struct DataSinkCfg {
        InstrumentMatrix instruments{};
        TimeCfg time{};
        SaveTargetEnum saveTarget = SaveTargetEnum::Json;
        std::optional<BlobConnParams> blobConnParams{};
        std::string savePath = "../dump/";
        bool showLogo = true;
        RuntimeCfg runtimeCfg{};

        void validate();
        [[nodiscard]] std::string prettyPrint() const;
        static DataSinkCfg fromFile(const std::string &path);
};
