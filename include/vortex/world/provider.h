#pragma once

#include "vortex/world/level.h"
#include "vortex/world/trial.h"

#include <filesystem>
#include <memory>
#include <string_view>

namespace vortex::world {
// Optional local provider binding. The source path is borrowed only during
// open(). Return an owned catalog or throw on failure. The host chooses the
// provider and storage location. No engine registry or process state.
// See examples/inspect and the installed inspector client.
using OpenLevelSource = std::unique_ptr<LevelSource>(const std::filesystem::path&);
struct Provider {
    std::string_view name;
    OpenLevelSource* open;
    std::string_view label{};
    bool directory = false;
};
}
