#include "vortex/render/first_person/render_workers.h"
#include "vortex/render/first_person/sprites/sprite_renderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef VORTEX_RENDER_PROFILE
#include "render_profile.h"
#include <new>

namespace vortex::render_profile {
std::uint64_t times[Count];
std::uint64_t work[WorkCount];
ProbeReading probes[ProbeCount];
bool probeEnabled = false;
}

namespace {
struct alignas(std::max_align_t) Allocation {
    std::size_t size;
};

std::size_t liveBytes = 0, peakBytes = 0, allocationCount = 0;
}

void* operator new(std::size_t size)
{
    if (size > std::size_t(-1) - sizeof(Allocation)) throw std::bad_alloc();
    auto* allocation = static_cast<Allocation*>(std::malloc(sizeof(Allocation) + size));
    if (!allocation) throw std::bad_alloc();
    new (allocation) Allocation{size};
    liveBytes += size;
    peakBytes = std::max(peakBytes, liveBytes);
    ++allocationCount;
    return allocation + 1;
}

void operator delete(void* pointer) noexcept
{
    if (!pointer) return;
    auto* allocation = static_cast<Allocation*>(pointer) - 1;
    liveBytes -= allocation->size;
    std::free(allocation);
}

void operator delete(void* pointer, std::size_t) noexcept { ::operator delete(pointer); }
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete[](void* pointer) noexcept { ::operator delete(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { ::operator delete(pointer); }
#endif

namespace {
using namespace vortex;
using namespace vortex::first_person;
using Clock = std::chrono::steady_clock;
using Nanoseconds = std::chrono::nanoseconds;

std::uint64_t nanos(Clock::time_point start)
{
    return std::chrono::duration_cast<Nanoseconds>(Clock::now() - start).count();
}

Texture pattern(int width, int height, unsigned seed)
{
    Texture result{width, height, std::vector<Rgb>(std::size_t(width) * height)};
    for (std::size_t i = 0; i < result.pixels.size(); ++i) {
        result.pixels[i] = {std::uint8_t(i * 13 + seed), std::uint8_t(i / width * 29 + seed),
                            std::uint8_t(i * 37 + i / width * 11 + seed)};
    }
    return result;
}

struct Geometry {
    Point a, b;
    std::uint16_t material;
};

enum class WallSet { Open, Grid, Partial, Dense, DensePartial };
enum class PlaneSet { Fixed, Scalar, None };
enum class SpriteSet {
    None, Default, Large, Transparent, Small, Overlap, OpaqueOverlap, Partial, Hidden, Offscreen, Few, Layers
};

struct Case {
    const char* name;
    double nearWall, farWall, height;
    WallSet walls;
    SpriteSet spriteSet = SpriteSet::None;
    PlaneSet planes = PlaneSet::Fixed;
    // The identity pass (strength zero) still swaps framebuffers.
    std::optional<double> strength{};
    int wallRows = 74;
};

constexpr Case cases[] = {
    {"dense", 29, 1800, 96, WallSet::Dense},
    {"open", 1600, 2400, 96, WallSet::Open, SpriteSet::None, PlaneSet::Fixed, 0},
    {"short", 95, 1500, 28, WallSet::Partial},
    {"scalar", 1600, 2400, 80, WallSet::Open, SpriteSet::None, PlaneSet::Scalar},
    {"sprites", 300, 1800, 100, WallSet::Partial, SpriteSet::Default},
    {"mixed", 95, 1000, 96, WallSet::DensePartial, SpriteSet::Default, PlaneSet::Fixed, .38},
    {"warp", 1600, 2400, 96, WallSet::Open, SpriteSet::None, PlaneSet::Fixed, .72},
    {"large-opaque", 300, 1800, 100, WallSet::Partial, SpriteSet::Large},
    {"large-transparent", 300, 1800, 100, WallSet::Partial, SpriteSet::Transparent},
    {"small", 300, 1800, 100, WallSet::Partial, SpriteSet::Small},
    {"overlap", 300, 1800, 100, WallSet::Partial, SpriteSet::Overlap},
    {"opaque-overlap", 300, 1800, 100, WallSet::Partial, SpriteSet::OpaqueOverlap, PlaneSet::None},
    {"partial", 95, 1800, 100, WallSet::Partial, SpriteSet::Partial},
    {"hidden", 29, 1800, 100, WallSet::Grid, SpriteSet::Hidden},
    {"offscreen", 300, 1800, 100, WallSet::Partial, SpriteSet::Offscreen},
    {"w02-walls", 110, 900, 96, WallSet::Grid, SpriteSet::None, PlaneSet::None},
    {"w02-few", 160, 900, 96, WallSet::Grid, SpriteSet::Few, PlaneSet::None, {}, 128},
    {"w02-overlap", 300, 900, 96, WallSet::Grid, SpriteSet::Overlap, PlaneSet::None},
    {"w02-tall", 27, 900, 120, WallSet::Grid, SpriteSet::None, PlaneSet::None, {}, 128},
    {"w02-far", 980, 1750, 96, WallSet::Open, SpriteSet::None, PlaneSet::None, {}, 57},
    {"w02-mixed", 95, 1000, 96, WallSet::DensePartial, SpriteSet::Default, PlaneSet::Fixed, .38, 73},
    {"w02-hidden", 29, 900, 100, WallSet::Grid, SpriteSet::Hidden, PlaneSet::None},
    {"w02-layers", 240, 900, 96, WallSet::Partial, SpriteSet::Layers, PlaneSet::Fixed, 0, 128},
};

std::vector<Geometry> makeGeometry(const Case& scene)
{
    const bool partial = scene.walls == WallSet::Partial || scene.walls == WallSet::DensePartial;
    const bool dense = scene.walls == WallSet::Dense || scene.walls == WallSet::DensePartial;
    const double first = partial ? -195 : -1000;
    const double last = partial ? -14 : 1000;
    std::vector<Geometry> walls{
        {{scene.farWall, -4000}, {scene.farWall, 4000}, 1},
        {{-100, -1100}, {scene.farWall, -1100}, 2},
        {{-100, 1100}, {scene.farWall, 1100}, 2},
    };
    const int segments = dense ? 96 : 16;
    for (int i = 0; i < segments; ++i) {
        const auto y = [&](int index) { return first + (last - first) * index / segments; };
        const auto x = [&](int index) { return scene.nearWall + (index % 3) * 3; };
        walls.push_back({{x(i), y(i)}, {x(i + 1), y(i + 1)}, 2});
    }
    if (scene.walls != WallSet::Open) {
        for (int i = 0; i < 160; ++i) {
            const double x = 350 + (i % 19) * 54;
            const int row = i / 19;
            const double y = -1200 + row * 280 + (i % 4) * 11;
            walls.push_back({{x, y}, {x + 23, y + 36}, 1});
        }
    }
    return walls;
}

struct Frames {
    explicit Frames(std::string_view mode, const char* path)
    {
        if (mode == "write") output.open(path, std::ios::binary);
        if (mode == "verify") input.open(path, std::ios::binary);
        if (!output.is_open() && !input.is_open()) throw std::runtime_error("frame file");
    }
    Frames() = default;

    void bytes(const void* data, std::size_t count)
    {
        const auto* first = static_cast<const char*>(data);
        if (output.is_open() && !output.write(first, count)) throw std::runtime_error("frame write");
        if (input.is_open()) {
            compared += count;
            while (count) {
                const auto chunk = std::min(count, scratch.size());
                if (!input.read(scratch.data(), chunk) ||
                    !std::equal(first, first + chunk, scratch.data()))
                    throw std::runtime_error("frame bytes differ");
                first += chunk;
                count -= chunk;
            }
        }
    }

    template<class T>
    void value(const T& object) { bytes(&object, sizeof(T)); }

    template<class T>
    void vector(const std::vector<T>& objects)
    {
        value(objects.size());
        if (!objects.empty()) bytes(objects.data(), objects.size() * sizeof(T));
    }

    void frame(const std::vector<std::uint32_t>& pixels, const RenderBuffers& buffers)
    {
        value('F');
        vector(pixels);
        vector(buffers.depth);
        value(buffers.wallCoverage.size());
        for (const auto& [begin, end] : buffers.wallCoverage) {
            value(begin);
            value(end);
        }
        vector(buffers.wallDepthColumns);
    }

    void finish()
    {
        if (output.is_open()) {
            output.close();
            if (!output) throw std::runtime_error("frame close");
        }
        if (input.is_open()) {
            if (input.peek() != std::char_traits<char>::eof())
                throw std::runtime_error("unexpected extra frame bytes");
            if (input.bad()) throw std::runtime_error("frame read");
            std::cerr << "Verified " << compared << " bytes\n";
        }
    }

private:
    std::ofstream output;
    std::ifstream input;
    std::uint64_t compared = 0;
    std::array<char, 65536> scratch{};
};

struct Materials {
    Texture tall = pattern(48, 74, 17);
    Texture other = pattern(33, 57, 42);
    Frames* frames = nullptr;
};

WallSample wallMaterial(const void* context, const RayHit& hit)
{
    const auto& materials = *static_cast<const Materials*>(context);
    const auto& texture = hit.type == 2 ? materials.tall : materials.other;
    const int x = std::min(int(hit.segmentPosition * hit.textureSpan * texture.width),
                           texture.width - 1);
    if (auto* frames = materials.frames) {
        frames->value('W');
        frames->value(hit.distance);
        frames->value(hit.type);
        frames->value(hit.segmentPosition);
        frames->value(hit.textureSpan);
        frames->value(x);
    }
    if (hit.type == 3) return {nullptr, 0, {117, 157, 234}};
    return {&texture, x, {}};
}

sprites::Bank makeSprites()
{
    sprites::Bank result;
    for (const auto [width, height] : {std::pair{29, 43}, {61, 22}}) {
        auto texture = pattern(width, height, 39);
        std::vector<std::uint8_t> indices(texture.pixels.size());
        for (std::size_t i = 0; i < indices.size(); ++i) {
            const auto x = i % width, y = i / width;
            indices[i] = ((x + y) % 7 != 0 && x / 5 % 3 != 0) ? 1 : 0;
        }
        result.images.push_back({std::move(texture), width / 2, height - 3, std::move(indices)});
    }
    auto opaque = result.images.front();
    std::fill(opaque.indices.begin(), opaque.indices.end(), 1);
    result.images.push_back(std::move(opaque));
    auto transparent = result.images.front();
    std::fill(transparent.indices.begin(), transparent.indices.end(), 0);
    result.images.push_back(std::move(transparent));
    return result;
}

struct LayerObservation {
    Frames* frames = nullptr;
    Clock::time_point start;
    std::uint64_t spriteTime = 0;
};

void layerObservation(void* context, std::size_t index, bool after,
                      const std::vector<std::uint32_t>& pixels)
{
    auto& observation = *static_cast<LayerObservation*>(context);
    auto* frames = observation.frames;
    if (!frames) {
        if (after) observation.spriteTime += nanos(observation.start);
        else observation.start = Clock::now();
        return;
    }
    frames->value('L');
    frames->value(index);
    frames->value(after);
    frames->vector(pixels);
}

void verifyDirectSprites(Frames& frames)
{
    constexpr int width = 319, height = 177;
    const auto bank = makeSprites();
    const std::vector<sprites::Instance> objects{
        {55, 15, -2, 135, 0, true, false},
        {55, 15, -2, 135, 2},
        {55 + 1e-9, 15, -2, 135, 1, false, true, false, true},
        {25, -15, 9, 48, 1, true, true, true},
        {2, 180, 1, 20, 1},
        {-1, 0, 0, 40, 0},
    };
    std::vector<double> columns(width);
    for (int x = 0; x < width; ++x) columns[x] = x % 5 < 3 ? 25.0 : 130.0;
    std::fill_n(columns.begin() + 259, 3, 25.0);
    const auto record = [&](const std::vector<sprites::Instance>& batch, sprites::DepthInput input) {
        std::vector<std::uint32_t> pixels(width * height, 0x12345678);
        std::vector<double> depth(pixels.size());
        for (std::size_t i = 0; i < depth.size(); ++i) {
            depth[i] = columns[i % width];
            if (input == sprites::DepthInput::MayContainNaN && i % 17 == 0)
                depth[i] = std::numeric_limits<double>::quiet_NaN();
        }
        sprites::render(pixels, depth, bank, batch, {0, 0, 0},
                        {width, height, 168.5, 25, columns.data()}, input);
        frames.vector(pixels);
        frames.vector(depth);
    };
    record(objects, sprites::DepthInput::MayContainNaN);
    record(objects, sprites::DepthInput::NoNaN);

    // Opaque coverage with live depth, wall-gated columns, and later equal-depth overlays.
    const std::vector<sprites::Instance> overlapping{
        {55, 0, 4, 85, 2},
        {55, 0, 4, 85, 2, true},
        {65, 0, 4, 85, 0},
        {65, 0, 39, 85, 1},
        {65, 25, 4, 85, 0},
        {55, 0, 4, 85, 1, true, true, false, true},
        {39, 15, 9, 48, 1, true, true},
    };
    record(overlapping, sprites::DepthInput::NoNaN);
}

constexpr std::size_t stackedLayerCount = 8;
using SpriteBatches = std::array<std::vector<sprites::Instance>, stackedLayerCount>;

std::size_t populateLayers(const Case& scene, SpriteBatches& batches)
{
    auto& objects = batches[0];
    auto& overlays = batches[1];
    switch (scene.spriteSet) {
    case SpriteSet::None:
        return 0;
    case SpriteSet::Default:
        for (int i = 0; i < 48; ++i)
            objects.push_back({45.0 + i * 8, (i % 8 - 4) * 12.0, i % 5 * 6.0,
                               45.0 + i % 6 * 9, std::size_t(i % 2), i % 3 == 0, i % 7 == 0});
        overlays.push_back({45, -48, 0, 45, 0, true, false, false, true});
        overlays.push_back({scene.nearWall + 1, -45, 30, 34, 1, false, false, true});
        break;
    case SpriteSet::Few:
        objects.push_back({74, -19, 9, 32, 0});
        objects.push_back({78, 26, 8, 38, 2});
        break;
    case SpriteSet::Layers:
        for (std::size_t i = 0; i < batches.size(); ++i) {
            const double distance = 95.0 - 7.0 * i;
            batches[i].push_back({distance, 3, 5, 60, i % 3});
            batches[i].push_back({distance, 3, 5, 60, 1, false, false, false, true});
        }
        return batches.size();
    case SpriteSet::Large:
        objects.push_back({36, 0, 2, 98, 2});
        break;
    case SpriteSet::Transparent:
        objects.push_back({36, 0, 2, 98, 3});
        break;
    case SpriteSet::Small:
        for (int i = 0; i < 768; ++i)
            objects.push_back({500.0 + i % 19 * 43, (i % 51 - 25) * 18.0,
                               (i % 9) * 12.0, 8.0 + i % 7, std::size_t(i % 3)});
        break;
    case SpriteSet::OpaqueOverlap:
        for (int i = 0; i < 96; ++i)
            objects.push_back({55.0 + i, 0, 12, 70, 2});
        break;
    case SpriteSet::Overlap:
        for (int i = 0; i < 96; ++i) {
            const int pair = i / 2;
            objects.push_back({65.0 + pair, 3, 6, 46, std::size_t(i % 3)});
        }
        break;
    case SpriteSet::Partial:
        for (int i = 0; i < 24; ++i)
            objects.push_back({155.0 + i * 4, -18, 6, 77, std::size_t(i % 3)});
        break;
    case SpriteSet::Hidden:
    case SpriteSet::Offscreen:
        for (int i = 0; i < 128; ++i)
            objects.push_back({160.0 + i, scene.spriteSet == SpriteSet::Hidden ? 0.0 : 1500.0,
                               6, 68, std::size_t(i % 3)});
        break;
    }
    return 2; // The empty overlay is also observed.
}

void measure(const Case& scene, int width, int height, int samples, Frames* frames,
             RenderWorkers& workers, bool recordWalls)
{
    const auto walls = makeGeometry(scene);
    StaticRayGrid grid([&](auto visit) {
        if (scene.walls == WallSet::Open) return;
        for (const auto& wall : walls) visit(wall.a, wall.b);
    });
    PreparedRayScene prepared;
    prepared.walls.reserve(walls.size());
    prepared.dynamicSurfaces.reserve(1);
    Materials materials;
    if (scene.wallRows != materials.tall.height)
        materials.tall = pattern(48, scene.wallRows, 17);
    const bool scalar = scene.planes == PlaneSet::Scalar;
    const PlaneBank planes{scalar ? pattern(37, 65, 25) : pattern(128, 128, 25),
                           scalar ? pattern(8, 9, 107) : pattern(128, 128, 107)};
    const auto bank = makeSprites();
    SpriteBatches batches;
    std::array<SpriteLayer, stackedLayerCount> layers{};
    const auto layerCount = populateLayers(scene, batches);
    for (std::size_t i = 0; i < layerCount; ++i) layers[i] = {&bank, &batches[i]};
    FisheyeEffect effect({1.17, scene.strength.value_or(0.0)});
    LayerObservation observation;
    SceneStyle style{};
    style.wallMaterial = wallMaterial;
    style.wallContext = &materials;
    style.ceilingColor = 0x5072a4ff;
    style.floorColor = 0x17161cff;
    style.planes = scene.planes == PlaneSet::None ? nullptr : &planes;
    style.planeRepeat = scalar ? 193.5 : 384.0;
    style.layers = layers.data();
    style.layerCount = layerCount;
    style.fisheye = scene.strength ? &effect : nullptr;
    style.observeLayer = layerObservation;
    style.layerContext = &observation;
    std::vector<std::uint32_t> pixels;
    RenderBuffers buffers;
    const double focal = width * .69;
#ifdef VORTEX_RENDER_PROFILE
    const auto emptyFrameBytes = liveBytes;
#endif
    for (int sample = -6; sample < (frames ? 0 : samples); ++sample) {
        const int pose = int((std::int64_t(sample) + 6) % 3);
        const CameraPose camera{pose * 2.125, -3.5 + pose * 2, .023 + pose * .071};
        const Point origin{camera.x, camera.y};
        const auto prepareStart = Clock::now();
        prepared.walls.clear();
        for (const auto& wall : walls)
            prepared.walls.push_back(prepareRaySurface(wall.a, wall.b, origin, wall.material, 1));
        prepared.dynamicSurfaces.assign(1, prepareRaySurface({189, 43}, {215, 73 + pose * 3.0},
                                                            origin, 3, .72));
        const View view{camera, {width, height, std::cos(camera.angle), std::sin(camera.angle),
                                 width * .5 / focal, focal, scene.height * .43},
                        scene.height, focal, prepared, scene.walls != WallSet::Open ? &grid : nullptr};
        const auto prepare = nanos(prepareStart);
        observation.frames = sample >= -3 ? frames : nullptr;
        materials.frames = recordWalls ? observation.frames : nullptr;
        observation.spriteTime = 0;
#ifdef VORTEX_RENDER_PROFILE
        std::fill_n(render_profile::times, render_profile::Count, 0);
        std::fill_n(render_profile::work, render_profile::WorkCount, 0);
        std::fill_n(render_profile::probes, render_profile::ProbeCount, render_profile::ProbeReading{});
        const auto startBytes = liveBytes;
        const auto startAllocations = allocationCount;
        peakBytes = liveBytes;
#endif
        const auto cpuStart = std::clock();
        const auto start = Clock::now();
        if (!workers.render(view, style, pixels, buffers)) throw std::runtime_error("render failed");
        const auto total = nanos(start);
        const auto cpuTotal = std::clock() - cpuStart;
#ifdef VORTEX_RENDER_PROFILE
        const auto retained = liveBytes - emptyFrameBytes;
        const auto transient = peakBytes - std::max(startBytes, liveBytes);
        const auto allocations = allocationCount - startAllocations;
#endif
        if (observation.frames) observation.frames->frame(pixels, buffers);
        if (sample < 0 && sample != -6) continue;
        if (frames) continue;
        std::cout << scene.name << ',' << width << ',' << height << ',' << sample << ','
                  << prepare << ',' << total << ',' << observation.spriteTime
                  << ',' << std::uint64_t(double(cpuTotal) * 1e9 / CLOCKS_PER_SEC);
#ifdef VORTEX_RENDER_PROFILE
        for (auto time : render_profile::times) std::cout << ',' << time;
        for (auto count : render_profile::work) std::cout << ',' << count;
        for (const auto& probe : render_profile::probes)
            std::cout << ',' << probe.calls << ',' << probe.samples << ','
                      << probe.elapsed << ',' << probe.clockPair;
        std::cout << ',' << retained << ',' << transient << ',' << allocations << ',' << grid.bytes();
#endif
        std::cout << '\n';
    }
}
}

int main(int argc, char** argv)
try {
    const std::string_view mode = argc > 1 ? argv[1] : "time";
    bool timing = mode == "time";
#ifdef VORTEX_RENDER_PROFILE
    render_profile::probeEnabled = mode == "probe";
    timing = timing || render_profile::probeEnabled;
#endif
    if ((!timing && mode != "write" && mode != "verify") || argc > 5 ||
        (!timing && argc < 3)) return 1;
    const int samples = timing && argc >= 3 ? std::stoi(argv[2]) : 31;
    if (samples < 1) return 1;
    const std::string_view filter = argc >= 4 ? argv[3] : "";
    // An explicit thread count selects frame/layer comparison without the ordered
    // wall trace, which is part of the original serial benchmark format.
    const bool recordWalls = argc < 5;
    const int threads = recordWalls ? 1 : std::stoi(argv[4]);
    if (threads < 0) return 1;
#ifdef VORTEX_RENDER_PROFILE
    if (threads != 1) return 1;
#endif
    RenderWorkers workers{static_cast<unsigned>(threads)};
    Frames frames = timing ? Frames{} : Frames{mode, argv[2]};
    if (timing) {
        std::cout << "scene,width,height,sample,prepare_ns,total_ns,layer_sprite_ns,process_cpu_ns";
#ifdef VORTEX_RENDER_PROFILE
        std::cout << ",setup_ns,rays_ns,projection_ns,material_ns,walls_ns,planes_ns,depth_ns,"
                     "sprites_ns,fisheye_ns,sprite_project_ns,sprite_clip_ns,sprite_runs_ns,"
                     "sprite_raster_ns,depth_init_ns,depth_expand_ns,depth_columns_ns,"
                     "projected,empty_rect,wall_columns,hidden_rects,"
                     "transparent_pixels,depth_tests,depth_rejects,stores,"
                     "gate_calls,gate_samples,gate_probe_ns,gate_clock_ns,"
                     "texel_calls,texel_samples,texel_probe_ns,texel_clock_ns,"
                     "write_calls,write_samples,write_probe_ns,write_clock_ns,"
                     "column_gate_calls,column_gate_samples,column_gate_probe_ns,column_gate_clock_ns,"
                     "retained_bytes,transient_bytes,allocations,grid_bytes";
#endif
        std::cout << '\n';
    }
    for (const auto [width, height] : {std::pair{320, 200}, {640, 400}, {1280, 720},
                                      {1920, 1080}, {2560, 1440}, {3840, 2160}, {641, 481}, {1279, 721}}) {
        for (const auto& scene : cases) {
            if (std::string_view(scene.name).substr(0, filter.size()) != filter)
                continue;
            measure(scene, width, height, samples, timing ? nullptr : &frames, workers, recordWalls);
        }
    }
    if (!timing) {
        verifyDirectSprites(frames);
        frames.finish();
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
