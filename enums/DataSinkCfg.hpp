#pragma once

#include "enums/BlobConnParams.hpp"
#include "enums/InstrumentMatrix.hpp"
#include "enums/SaveTargetEnum.hpp"
#include "enums/TimeCfg.hpp"
#include "enums/specsCfg.hpp"

#include <optional>
#include <string>


struct DataSinkCfg {
        InstrumentMatrix instruments{};
        TimeCfg time{};
        SaveTargetEnum saveTarget = SaveTargetEnum::Json;
        std::optional<BlobConnParams> blobConnParams{};
        specsCfg sCfg{};

        void validate();
        [[nodiscard]] std::string prettyPrint() const;
        static DataSinkCfg fromFile(const std::string &path);
};
