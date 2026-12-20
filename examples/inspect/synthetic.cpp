#include <vortex/world/provider.h>

#include <filesystem>
#include <memory>
#include <stdexcept>

namespace synthetic_source {
namespace {
class Synthetic final : public vortex::world::LevelSource {
public:
    vortex::world::LightProfile lighting() const override {
        return {"Neutral material response, no original emitters"};
    }
    std::size_t count() const override { return 1; }
    vortex::world::Level read(vortex::world::Id index) const override {
        if (index) throw std::out_of_range("Unknown level");
        vortex::world::Level level;
        level.name = "Tidal station";
        const auto tile = level.addMaterial("Mosaic", {2, 1, {{24, 72, 81}, {112, 221, 193}}});
        const auto alternate=level.addMaterial("Foam", {2,1,{{97,208,255},{75,140,172}}});
        using namespace vortex::animation;
        level.animations.emplace(tile,Clip({{Id(tile),100000},{Id(alternate),200000}}));
        auto& room = level.regions.emplace_back();
        room.vertices = {{0, 0}, {8, 0}, {0, 6}};
        room.polygons.push_back({{0, 1, 2}});
        room.space = {vortex::VerticalRange{-2, 8}, tile, tile};
        level.boundaries.push_back({{{0, 0}, {8, 0}}, tile, tile, 0});
        level.entities.push_back({"Float", {1.5, 2}, 1, 0, 0, tile});
        level.dynamics.push_back({"Tide", {1.5, 2}, .75, vortex::world::none, 0, {{"period", 3.5}}});
        auto& gate = level.dynamics.emplace_back();
        gate.kind = "Shutter";
        gate.position = {4,0};
        gate.boundary = 0;
        auto& door = gate.door.emplace();
        door.frame = level.boundaries.front().line;
        door.motion = vortex::world::Motion::splitVertical;
        door.bottom = -2;
        door.top = 8;
        door.thickness = .05;
        return level;
    }
};
}

std::unique_ptr<vortex::world::LevelSource> open(const std::filesystem::path&) {
    return std::make_unique<Synthetic>();
}
}
