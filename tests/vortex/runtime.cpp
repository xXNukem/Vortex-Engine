#include <vortex/effects/panel_contacts.h>
#include <vortex/render/first_person/decals/panel_paint.h>
#include <vortex/render/first_person/sprites/panels.h>
#include <vortex/world/aim.h>
#include <iostream>
#include <stdexcept>
using namespace vortex;
namespace w = world;
namespace fx = effects;
static void check(bool ok) {
    if (!ok) throw std::runtime_error("runtime contract");
}
int main() {
    w::Walker probe;
    w::BodyProfile options;
    options.gain = .5;
    options.speed = 100;
    options.firstStride = 4;
    options.spacing = 10;
    probe.configure(options);
    probe.bind(std::make_shared<w::WalkMap>(), {});
    const auto solid = [](const w::Cylinder& c) {
        return std::optional<w::Cylinder>{c};
    };
    std::vector<w::Cylinder> blockers;
    check(probe.locomotion(1, 0, false, .1, blockers, solid) == 1 && probe.moving && probe.pose.x == 5);
    check(probe.locomotion(1, 0, false, 0, blockers, solid) == 0 && probe.forwardSpeed == .5);
    blockers.push_back({{17, 0}, 2, 0, 40});
    check(probe.locomotion(1, 0, false, .1, blockers, solid) == 0 && !probe.moving && probe.pose.x == 5);
    check(probe.gait == math::pi * .5);
    w::Walker player;
    w::Door d;
    d.frame = {{0, 0}, {100, 0}};
    d.thickness = 4;
    d.motion = w::Motion::hinge;
    player.bind(std::make_shared<w::WalkMap>(), {{41, d}});
    player.doors.scrub(41, 1);
    const auto leaf = player.doors.pose(41).parts[0];
    const auto p = segmentPoint(leaf.line.a, leaf.line.b, .5);
    check(std::abs(p.y) > 40);
    fx::PanelContacts contacts;
    contacts.bind({}, player.doors, {});
    auto h = contacts.trace(player, {p.x - 10, p.y, 25}, {p.x + 10, p.y, 25});
    check(h && h->attached && contacts.mechanism(h->surfaceId) == 41);
    auto pose = contacts.resolve(player.doors, h->surfaceId, h->restPoint);
    check(pose && std::abs(pose->point.x - h->point.x) < 1e-10);
    player.doors.scrub(41, 0);
    pose = contacts.resolve(player.doors, h->surfaceId, h->restPoint);
    check(pose && std::abs(pose->point.y) < 3);
    check(!contacts.trace(player, {p.x - 10, p.y, 25}, {p.x + 10, p.y, 25}));
    w::Panel panel{{50, -10}, {50, 10}, 0, 60, 1, true};
    std::vector<w::Panel> panels(40, panel);
    contacts.bind(panels, player.doors, {41}, {true, false, true, true, false});
    auto glass = contacts.trace(player, {70, 6, 25}, {40, 6, 25});
    check(glass && !glass->attached && glass->surfaceId == 0 && contacts.strips.at(0).masked);
    check(!contacts.trace(player, {40, 6, 25}, {70, 6, 25}));
    check(!contacts.trace(player, {70, 6, 25}, {51, 6, 25}));
    auto uv = fx::localPoint(*glass, panel, 1);
    const auto placed = fx::panelPose(panel, uv.x, uv.y);
    check(placed.point.x == glass->point.x && placed.point.y == glass->point.y);
    contacts.bind(panels, player.doors, {41}, {false, false, false, false, true});
    check(!contacts.trace(player, {70, 6, 25}, {40, 6, 25}));
    std::vector<int> targets{7, 9};
    const auto project = [](int) {
        return std::optional<w::AimTarget>{{{20, 0}, 0, 40, 4}};
    };
    auto ignore = [](int, double) {
    };
    const w::AimRay ray{{0, 0}, 20, 0, 0};
    auto first =
        w::aim({}, ray, {w::TargetOrder::firstChord, 20, 0, 0, 0, 0}, targets, project, ignore, ignore);
    check(first.actor == &targets.front() && first.distance == 16);
    auto last =
        w::aim({}, ray, {w::TargetOrder::lastCentre, 20, 0, 0, 0, 0}, targets, project, ignore, ignore);
    check(last.actor == &targets.back() && last.distance == 20);
    fx::ShotGroup group;
    int budget = 5;
    for (int i = 0; i < 10; ++i) {
        group.add(ray.at(first.distance), first.distance);
        group.rear(glass, ray.origin, first.distance, first.half, 128, budget);
    }
    check(!budget && group.hits == 10 && group.wall);
    auto image = sprites::fromRgba({1, 2, 3, 0, 4, 5, 6, 127, 7, 8, 9, 128, 10, 11, 12, 255}, 4, 1);
    check(image.indices == std::vector<std::uint8_t>({0, 0, 1, 1}));
    std::uint8_t rgba[16]{};
    composeMask(rgba, image.texture.pixels.data(), image.indices.data(), 4);
    check(!rgba[3] && !rgba[7] && rgba[11] == 255 && rgba[15] == 255 && rgba[0] == 1);
    std::cout << "hinge, mask, stable tie, range, attachment, pellet budget, alpha passed\n";
}
