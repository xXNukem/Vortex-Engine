#include <vortex/render/lighting.h>
#include <vortex/render/first_person/render_workers.h>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <iomanip>
#include <stdexcept>

namespace {
using namespace vortex::lighting;
using namespace vortex::perspective;
using Clock = std::chrono::steady_clock;
Quad plane(double x, double y, double z, unsigned tag) {
    return {{Vertex{{x, y, z}, 0, 0}, Vertex{{x + 64, y, z}, 1, 0}, Vertex{{x + 64, y + 64, z}, 1, 1},
             Vertex{{x, y + 64, z}, 0, 1}},
            {0xffffffffu},
            tag};
}
void run(unsigned count, bool cluster) {
    Field field;
    vortex::first_person::RenderWorkers pool;
    Batch fixed, doors;
    for (unsigned i = 0; i < 512; ++i) {
        const unsigned row = i / 32;
        fixed.push_back(plane((i % 32) * 128, row * 128, 0, i));
    }
    Catalog atlas;
    for (int i = 0; i < 64 * 64; ++i)
        atlas.rgba.push_back((i / 64 % 6 && i % 5) ? 0u : 0xffffffffu);
    auto mask = plane(0, 0, 14, 512);
    mask.tile = {0, 64, 64};
    doors.push_back(mask);
    std::vector<Light> lights(count);
    Settings settings;
    settings.fixedRevision = 1;
    unsigned revision = 1;
    for (unsigned i = 0; i < count; ++i) {
        auto& l = lights[i];
        l.id = i + 1;
        l.position = {32. + (cluster ? i % 8 : (i % 32) * 128), 32. + (cluster ? i / 8 % 8 : i / 32 * 128),
                      32};
        l.radius = 70;
        l.intensity = .7;
    }
    const auto test = [&](const char* label, int runs, auto edit) {
        std::vector<double> times;
        for (int i = 0; i < runs; ++i) {
            edit(i);
            const auto start = Clock::now();
            field.update(fixed, doors, atlas, {}, revision, lights, i * .016, settings, &pool);
            times.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
        }
        std::sort(times.begin(), times.end());
        const auto& s = field.stats();
        std::cout << (cluster ? "cluster" : "spread") << "," << count << "," << label << ","
                  << times[runs / 2] << "," << times[(runs - 1) * 95 / 100] << ","
                  << times[(runs - 1) * 99 / 100] << "," << s.bytes << "," << s.rays << "," << s.hits << ","
                  << s.misses << "," << s.transferred << "\n";
    };
    test("cold", 1, [](int) {});
    test("warm", 101, [](int) {});
    if (!count) return;
    test("color", 101, [&](int i) { lights.front().color.g = i * .01f; });
    if (field.stats().rays) throw std::runtime_error("color");
    lights.front().animation.tracks[0].keys = {{0, 0}, {.5, 1}, {1, 0}};
    test("curve", 101, [&](int i) { lights.front().animation.phase = i * .01; });
    test("animate", 101, [&](int) {
        for (auto& l : lights)
            if (l.animation.tracks[0].keys.empty()) l.animation.tracks[0].keys = {{0, 0}, {.5, 1}, {1, 0}};
    });
    if (field.stats().rays) throw std::runtime_error("time");
    test("moveAnimated", 101, [&](int i) { lights[0].position.x = 22 + .2 * i; });
    for (auto& lamp : lights)
        lamp.animation = {};
    test("move", 101, [&](int i) { lights[0].position.x = 22 + .2 * i; });
    test("door", 101, [&](int i) {
        doors.front() = plane(i * .22, 0, 14, 512);
        doors.front().tile = mask.tile;
        ++revision;
    });
    test("geometry", 101, [&](int i) {
        ++*settings.fixedRevision;
        fixed[0] = plane(0, 0, i * .05, 0);
        ++revision;
    });
}
}
int main() {
    std::cout << std::fixed << std::setprecision(5)
              << "scene,count,edit,p50ms,p95ms,p99ms,bytes,probes,hits,misses,uploadBytes\n";
    for (unsigned n : {0, 1, 16, 32, 64, 128, 256, 512})
        run(n, false);
    run(128, true);
}
