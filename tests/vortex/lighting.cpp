#include <vortex/render/lighting.h>
#include <vortex/render/first_person/render_workers.h>
#include <array>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace vortex::lighting;
using namespace vortex::perspective;
void check(bool result, const char* why) {
    if (!result) throw std::runtime_error(why);
}
Quad panel(double x, unsigned tag) {
    return {{Vertex{{x, 4, 0}, 0, 1}, Vertex{{x, -4, 0}, 1, 1}, Vertex{{x, -4, 8}, 1, 0},
             Vertex{{x, 4, 8}, 0, 0}},
            {0xffffffffu},
            tag};
}
}
int main() {
    Light lamp;
    lamp.id = 1;
    lamp.position = {0, 0, 4};
    lamp.radius = 16;
    lamp.falloff = 1;
    check(weight(lamp, {8, 0, 4}) == .5, "falloff");
    lamp.shape = Shape::Cone;
    check(!weight(lamp, {-1, 0, 4}) && !weight(lamp, {1, 0, 6}), "spread");
    auto& curve = lamp.animation.tracks[0];
    curve.keys = {{0, 0}, {.5, 1}, {1, 0}};
    lamp.animation.repeat = Repeat::PingPong;
    for (unsigned i = 0; i < 4; ++i) {
        curve.interpolation = Interpolation(i);
        check(curve.sample(.5) == 1 && !curve.sample(0), "keys");
        check(lamp.energy(.125) == lamp.energy(1.875), "clock");
    }
    curve.keys[1].time = 0;
    check(!lamp.valid(), "duplicate time");
    lamp.animation = {};
    Catalog atlas;
    atlas.rgba = {0, 0xffffffffu, 0xffffffffu, 0};
    auto grill = panel(3, 1);
    grill.tile = {0, 2, 2};
    check(transmission({0, 2, 6}, {8, 2, 6}, {grill}, atlas) == white, "open texel");
    check(transmission({0, 2, 2}, {8, 2, 2}, {grill}, atlas) == Color{}, "blocked texel");
    check(transmission({0, 2, 12}, {8, 2, 12}, {grill}, atlas) == white, "above opening");
    std::vector<Surface> policy(3);
    policy[1].response.transmission = {0, 1, .5f};
    check(transmission({0, 0, 4}, {8, 0, 4}, {panel(3, 1), panel(4, 1)}, atlas, policy) == Color{0, 1, .25f},
          "filters");
    Settings settings;
    settings.spacing = .5;
    const Batch world = {panel(8, 2), panel(500, 2)};
    Batch doors = {grill};
    Field field;
    vortex::first_person::RenderWorkers workers(3);
    std::vector<Light> lights{lamp, lamp};
    lights[1].id = 2;
    lights[1].position.x = 494;
    const auto update = [&](unsigned revision) {
        field.update(world, doors, atlas, policy, revision, lights, .2, settings, &workers);
    };
    update(1);
    check(field.stats().rays > 0, "empty preparation");
    lights[0].color = {.75, 0, 0};
    lights[0].intensity = 2;
    lights[0].animation.tracks[2].keys = {{0, 1}, {1, 0}};
    settings.ambient = {};
    update(1);
    check(!field.stats().rays, "energy changed visibility");
    atlas.rgba[1] = 0x123456ff;
    update(2);
    check(!field.stats().rays, "paint changed visibility");
    std::mt19937 rng(20);
    for (unsigned j = 3; j < 103; ++j) {
        if (j % 3 && j < 80)
            lights.front().position.y = double(rng() % 30) / 10;
        else
            doors.front().corners[1].position.x = double(rng() % 70) / 10;
        if (j == 80) lights.erase(lights.begin());
        update(j);
        Field reference;
        reference.update(world, doors, atlas, policy, j, lights, .2, settings);
        check(field.map().words == reference.map().words, "cache drift");
        check(field.stats().hits >= 1, "distant light invalidated");
    }
    lights.clear();
    update(103);
    check(field.map().shade(0, 0, 0, 0xffffffff) == 255, "residual");
    lights = {lamp, lamp};
    lights.back().id = 2;
    lights.back().position.x = 494;
    settings.work = 1;
    settings.fixedRevision = 1;
    update(104);
    check(field.stats().pending > 0, "budget");
    lights.front().position.z = 5;
    for (int i = 0; i < 8; ++i)
        update(104);
    check(!field.stats().pending, "refinement");
    Field fresh;
    settings.work = 0;
    fresh.update(world, doors, atlas, policy, 104, lights, .2, settings);
    check(field.map().words == fresh.map().words, "superseded work");
    check(!field.visible({0, 0, 4}, {9, 0, 4}, atlas), "occluded target");
    const auto plane = field.slice(atlas, 5, 1, 1, false, &workers);
    check(plane.sampleWorld(.5, .5) > 0, "slice");
    lights[1].id = 1;
    bool caught = false;
    try {
        update(104);
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    check(caught, "duplicate light");
    lights[1].id = 2;
    update(104);
    check(field.map().words == fresh.map().words, "recovery");
    auto prior = field.map().words;
    lights[0].position.y = 1.5;
    update(104);
    for (const auto r : field.map().changes)
        std::copy(field.map().words.begin() + r.start, field.map().words.begin() + r.end,
                  prior.begin() + r.start);
    check(field.map().words == prior, "replay partial upload");
    check(field.stats().transferred < field.map().words.size() * 4, "range update");
    const auto unchanged = field.stats().hits;
    doors[0] = panel(6, 1);
    update(105);
    check(field.stats().hits && unchanged, "static index lost");
    policy.resize(4);
    policy[3].billboard = true;
    doors.push_back(panel(3, 3));
    for (unsigned i = 0; i < 32; ++i) {
        doors.back() = panel(2 + .01 * i, 3);
        if (i == 9) doors.front() = panel(4, 1);
        if (i == 12) policy[1].response.transmission = {1, 0, 0};
        if (i == 19) lights.front().position.z += 2;
        if (i == 25) ++*settings.fixedRevision;
        update(106 + i);
        Field reference;
        reference.update(world, doors, atlas, policy, 1, lights, .2, settings);
        check(field.map().words == reference.map().words, "moving receivers and masks");
    }
    Light transient = lamp;
    transient.birth = 10;
    transient.lifetime = .5;
    transient.animation.variation = .7;
    check(transient.energy(9) == Color{} && transient.energy(10.5) == Color{} &&
              transient.energy(10.1) == transient.energy(10.1),
          "transient clock");
    for (auto type : {Shape::Omni, Shape::Directional, Shape::Cone, Shape::Beam, Shape::Rectangle}) {
        transient.shape = type;
        check(weight(transient, {2, 0, 4}) > 0 && !weight(transient, {200, 0, 4}), "beam bounds");
    }
    std::cout << "100 differential updates passed\n";
}
