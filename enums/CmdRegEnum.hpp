#pragma once

#include <cstdint>
#include <stdexcept>
#include <string_view>

enum class CmdRegEnum : std::uint8_t {
    Shutdown,
    ModifySubscription,
    OverrideConfigInterval,
    ShowConfig,
    ShowStatus,
    ShowImportedModules,
    GcCollect
};

constexpr std::string_view toString(
    CmdRegEnum cmd
) {
    switch (cmd) {
        case CmdRegEnum::Shutdown:
            return "shutdown";
        case CmdRegEnum::ModifySubscription:
            return "modify_subscription";
        case CmdRegEnum::OverrideConfigInterval:
            return "override_interval";
        case CmdRegEnum::ShowConfig:
            return "show_config";
        case CmdRegEnum::ShowStatus:
            return "show_status";
        case CmdRegEnum::ShowImportedModules:
            return "show_imported_modules";
        case CmdRegEnum::GcCollect:
            return "gc_collect";
    }
    throw std::invalid_argument("Invalid CmdRegEnum value");
}
