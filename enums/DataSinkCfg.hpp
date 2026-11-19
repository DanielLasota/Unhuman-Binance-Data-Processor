#pragma once

#include "enums/BlobConnParams.hpp"
#include "enums/InstrumentMatrix.hpp"
#include "enums/SaveTargetEnum.hpp"
#include "enums/TimeCfg.hpp"
#include "enums/sCfg.hpp"

#include <optional>
#include <string>


struct DataSinkCfg {
        InstrumentMatrix instruments{};
        TimeCfg time{};
        SaveTargetEnum saveTarget{};
        std::optional<BlobConnParams> blobConnParams{};
        sCfg sCfg{};
        std::string sourcePath{};

        void validate();
        [[nodiscard]] std::string prettyPrint() const;
        static DataSinkCfg fromFile(const std::string &path);
};
