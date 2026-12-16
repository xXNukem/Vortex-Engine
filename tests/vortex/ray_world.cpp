#include "test_check.h"

#include <vortex/core/graphics/texture_bank.h>
#include <vortex/core/math/constants.h>
#include <vortex/render/first_person/ray_world.h>
#include <vortex/render/first_person/raycast/raycast_geometry.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/scene_renderer.h>
#include <vortex/render/first_person/walls/wall_raster.h>
#include <vortex/render/first_person/walls/paired_strip.h>
#include <vortex/render/first_person/walls/wall_catalog.h>

#include <cmath>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::first_person;
using vortex_test::check;
using vortex_test::reject;

RayHit center(const View& view) {
    const auto ray=columnRay(view.projection,view.projection.width/2);
    const Point origin{view.camera.x,view.camera.y};
    return view.grid ? view.grid->cast(view.scene,origin,ray,view.grid->backtrack(origin))
                     : castPreparedSceneRay(view.scene,ray);
}
void pairedEdges() {
    // At focal length 64 the near face ends at x=64, exactly a worker
    // boundary. Its last inclusive pair is 32. The far face fills the view.
    const FixedSegment near{32768, 32768, 32768, 0};
    const FixedSegment far{65536, 65536, 65536, -65536};
    const FixedSegment faces[]{near, far};
    RayWorld world;
    RenderWorkers workers(2);
    SceneStyle style;
    TextureBank bank;
    bank.textures = {{1, 1, {{255, 0, 0}}}, {1, 1, {{0, 0, 255}}}};
    WallCatalog walls{&bank};
    walls.bind(style);
    RenderBuffers results;
    std::vector<std::uint32_t> pixels;
    for (auto index : {RayIndex::scan, RayIndex::forceGrid}) {
        world.replace([](auto emit) {
            emit({128, 128}, {128, 0}, 0);
            emit({256, 256}, {256, -256}, 1);
        }, index);
        auto view = world.prepare({}, {128, 80, 32, 64, math::pi / 2, 0, 0, {1, 1}});
        const auto checkColor = [&](int end) {
            check(workers.render(view, style, pixels, results), "paired workers");
            for (int x = 0; x < 128; ++x)
                check(pixels[40 * 128 + x] == (x < end ? 0xff0000ffu : 0x0000ffffu), "edge coverage");
        };
        checkColor(64);
        view.pairedEdges = true;
        checkColor(64);
        view.wallBaseContext = faces;
        view.wallRows = [](const void* ctx, const RayHit& hit) {
            return WallRows{WallRows::Paired, static_cast<const FixedSegment*>(ctx)[hit.type], 65536, 0};
        };
        checkColor(66);
        const auto inspect = [](void*, int x, const RayHit& hit, const ProjectedColumn& column) {
            const bool edge = x == 64 || x == 65;
            check(hit.sampleColumn == (edge ? x : -1), "edge destination");
            check(hit.distance == (x < 66 ? 128 : 256) && hit.world.x == hit.distance,
                  "source depth changed");
            check(column.top == (x < 66 ? 24 : 32) && column.bottom == (x < 66 ? 56 : 48),
                  "wrong source height");
            if (edge) {
                check(std::abs(hit.world.y - (x == 64 ? 3 : 1)) < 1e-10, "source lane changed");
                const auto texel = projectPairedStripAt({32768, 32768, 32768, 0}, 65536, 0,
                                                        hit.segmentPosition, 128, 64, hit.sampleColumn);
                check(texel.column == x && texel.pair == 63, "edge material phase");
            }
            return true;
        };
        check(visitWallColumns(view, inspect, nullptr), "edge visitor");
        view.extendedPairEdges = true;
        checkColor(66);
        check(visitWallColumns(view, inspect, nullptr), "extended grid edge visitor");
        view.extendedPairEdges = false;
        check(center(view).type == 1 && center(view).sampleColumn == -1, "direct cast changed");
        check(!projectPairedStripAt(near, 65536, 0, .9, 128, 64, 66).pair, "outside pair accepted");
        // Equal projected heights retain the original ray at the boundary.
        const FixedSegment tied[]{near, {32768, 32768, 32768, -32768}};
        view.wallBaseContext = tied;
        checkColor(64);
        view.wallBaseContext = faces;
        view.pairedEdges = false;
        checkColor(64);
        view.pairedEdges = true;
        view.wallRows = [](const void*, const RayHit&) { return WallRows{WallRows::Paired}; };
        checkColor(64);
        view.wallRows = [](const void*, const RayHit&) { return WallRows{WallRows::Continuous}; };
        checkColor(64);
    }
}

// Full segment depths -64..192 at lateral -64. The physical subsegment
// hit is in front, even though its local fraction maps behind the eye if
// applied to the full segment. The visible span covers pairs 0..43.
// Heights 256..85 with Q8 step -994 give 131 at pair 32.
void mergedSpan() {
    WallRows rows{WallRows::Paired, {-16384, 16384, 49152, 16384}, 65536, 0};
    const auto sample = [&] { return projectPairedWall(256, 80, 128, 64, 128, 128, .125, rows); };
    check(sample().unclippedTop == -23.5, "invalid span fallback");
    rows.spanPosition = .75;
    const auto merged = sample();
    check(merged.unclippedTop == -24.5 && merged.unclippedBottom == 105.5 && merged.depth == 128,
          "merged span crosses camera");
    rows.spanPosition = 1.5;
    check(sample().unclippedTop == -23.5, "invalid override fallback");
}

void extendedEdges() {
    // At depth 284 the physical rear wall covers columns 70..185.
    // Quantized inclusive pairs start at 36 and end at 92. The left
    // side rises to 60 and 58 rows at pairs 35 and 36, and the right
    // side ties the 57-row rear at pair 92.
    RayWorld world;
    world.replace([](auto emit) {
        emit({28, 128}, {284, 128}, 0);
        emit({284, 128}, {284, -128}, 1);
        emit({284, -128}, {28, -128}, 2);
    });
    auto view = world.prepare({}, {256, 80, 64, 128, math::pi / 2});
    const FixedSegment faces[]{{7168, 32768, 72704, 32768}, {72704, 32768, 72704, -32768},
                               {72704, -32768, 7168, -32768}};
    view.wallBaseContext = faces;
    view.wallRows = [](const void* ctx, const RayHit& hit) {
        return WallRows{WallRows::Paired, static_cast<const FixedSegment*>(ctx)[hit.type], 65536, 0};
    };
    view.pairedEdges = true;
    const auto inspect = [](void* data, int x, const RayHit& hit, const ProjectedColumn&) {
        const auto extended = *static_cast<const bool*>(data);
        const int first = extended ? 74 : 70;
        const int last = extended ? 183 : 185;
        check(hit.type == (x < first ? 0 : x > last ? 2 : 1), "second pair and right edge tie");
        return true;
    };
    for (bool enabled : {false, true, false}) {
        view.extendedPairEdges = enabled;
        check(visitWallColumns(view, inspect, &enabled), "extended edge visitor");
    }
}

void scene() {
    RayWorld world;
    const CameraPose camera{0,0,0};
    RayViewport viewport{15,8,.5,1,1.2,0,0,{1,1}};
    struct Face { Point a,b; std::uint16_t material; };
    struct Group { std::vector<Face> faces; };
    const std::vector<Group> groups{{{{{3,2},{3,-2},12}}}};
    for (bool force:{false,true}) {
        world.replace([](auto emit) {
            emit({8,5},{8,-5},10);
            emit({5,5},{5,-5},11);
        },force ? RayIndex::forceGrid : RayIndex::automatic);
        auto view=world.prepare(camera,viewport);
        check(bool(view.grid)==force && center(view).type==11 && center(view).world.x==5,"static selection");
        auto doors=world.prepare(camera,viewport,&groups,[](const auto&){return .75;});
        const auto hit=center(doors);
        check(hit.type==12 && hit.world.x==3 && hit.textureSpan==.75,"moving face");
        auto open=world.prepare(camera,viewport,&groups,[](const auto&){return 0.;});
        check(open.scene.dynamicSurfaces.empty() && center(open).type==11,"stationary camera retained moving face");
        auto moved=world.prepare({1,0,0},viewport);
        check(center(moved).distance==4,"stale camera origin");
    }
    reject([&] {
        world.replace([](auto emit){emit({NAN,0},{1,1},2);});
    }, "accepted bad source");
    check(center(world.prepare(camera,viewport)).type==11,"bad replacement lost scene");
    world.replace([](auto emit){emit({4,6},{4,-6},1);});
    const auto fresh=world.prepare(camera,viewport);
    check(center(fresh).type==1 && center(fresh).distance==4 && !fresh.grid,"stale index");
    SceneStyle style;
    TextureBank bank;
    bank.textures.resize(2);
    WallCatalog walls{&bank,nullptr,{},{10,80,40}};
    walls.bind(style);
    RenderBuffers buffers;
    std::vector<std::uint32_t> image;
    check(render(fresh,style,image,buffers) && image.at(4*15+7)==0x0a5028ff,"absent wall fallback");
    bank.textures[1]={1,1,{{30,33,90}}};
    check(render(fresh,style,image,buffers) && image.at(4*15+7)==0x1e215aff,"material replacement");
}
}
int main() try { scene(); pairedEdges(); mergedSpan(); extendedEdges(); return 0; }
catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
