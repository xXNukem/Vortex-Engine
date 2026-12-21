#include <vortex/world/level_validation.h>
#include <vortex/world/lighting_profile.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
namespace w = vortex::world;
void require(bool ok) {
    if (!ok) throw std::runtime_error("Light exchange mismatch");
}
template <class Test> void reject(Test test) {
    try {
        test();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("Invalid lighting accepted");
}
}

int main() {
    namespace fs = std::filesystem;
    const auto target = fs::current_path() / "synthetic-light-test.vlight";
    require(!fs::exists(target));
    w::Level level;
    auto& base = level.lighting.emplace();
    base.identity = {"independent", "floor 1", "release-3"};
    base.environment.width = base.environment.height = 1;
    base.environment.cells.resize(1);
    base.environment.cells.front().enabled = true;
    const auto material = level.addMaterial("Glass", {1, 1, {{24, 72, 81}}});
    level.images[material].emission = {1};
    base.materials[material] = {};
    base.lights.resize(3);
    for (unsigned i = 0; i < base.lights.size(); ++i)
        base.lights[i].id = (1ULL << 59) + i;
    w::validate(level);
    auto edited = base;
    edited.lights[0].color = {0, 0, 1};
    edited.lights[1].enabled = false;
    edited.lights.emplace_back().id = 4;
    auto& lamp = edited.lights.back();
    edited.labels[lamp.id] = "Lámpara \"B\"";
    lamp.animation.tracks[0].keys = {{0, 1}, {1, 0}};
    lamp.lifetime = 1;
    lamp.shape = vortex::lighting::Shape::Rectangle;
    edited.controls.sky = {1, 0, .5f};
    edited.materials[material].transmission = {.5f, 0, .25f};
    w::writeLightingProfile(target, base, base);
    require(fs::file_size(target) < 100);
    w::writeLightingProfile(target, base, edited);
    w::LightingChanges changes;
    const auto result = w::readLightingProfile(target, base, &changes);
    require(result.lights.size() == 4 && changes.lights.size() == 3 && changes.materials.size() == 1);
    require(result.lights[0].color.b == 1 && result.lights[0].color.r == 0 && !result.lights[1].enabled);
    require(result.lights[3].shape == lamp.shape && result.lights[3].energy(.5).b == .5f);
    require(result.environment.sky == edited.controls.sky);
    require(result.labels == edited.labels);
    require(result.materials.at(material).transmission == edited.materials.at(material).transmission);
    auto wrong = base;
    wrong.identity.revision = "release-4";
    reject([&] { w::readLightingProfile(target, wrong); });
    wrong = edited;
    wrong.lights.back().id = wrong.lights.front().id;
    reject([&] { w::writeLightingProfile(target, base, wrong); });
    require(w::readLightingProfile(target, base).lights.size() == 4);
    std::ofstream(target, std::ios::app) << "end";
    reject([&] { w::readLightingProfile(target, base); });
    std::ofstream(target) << "VortexLight1 independent \"floor 1\" release-3\nend";
    reject([&] { w::readLightingProfile(target, base); });
    std::ofstream(target) << "VortexLight1 \"independent\" \"floor 1\" \"release-3\"\nmaterial 0 1 1";
    reject([&] { w::readLightingProfile(target, base); });
    std::ofstream(target) << "VortexLight1 \"independent\" \"floor 1\" \"release-3\"\nlabel -1 \"test\"\nend";
    reject([&] { w::readLightingProfile(target, base); });
    std::ofstream(target) << "VortexLight1 \"independent\" \"floor 1\" \"release-3\"\nlabel 4 \"test\"\nend";
    reject([&] { w::readLightingProfile(target, base); });
    fs::remove(target);
    reject([&] { w::readLightingProfile(target, base); });
    require(base.lights[1].enabled && base.lights.size() == 3);
}
