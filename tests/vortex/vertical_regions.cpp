#include "vortex/render/first_person/walls/vertical_bands.h"

#include "vortex/render/first_person/planes/plane_regions.h"
#include "vortex/render/first_person/render_workers.h"
#include "vortex/render/first_person/scene_renderer.h"

#include <cstdint>
#include <cstdio>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Vertical regions failed at %d\n",__LINE__); return 1; } } while (false)

int main() {
    using namespace vortex;
    using namespace vortex::first_person;
    std::vector<VerticalBand> bands;
    BoundarySide a{{0,64},1,2,3}, b{{0,64},4,5,6};
    const auto prepare = [&](Point origin) {
        bands.clear();
        appendBoundary(bands,{16,-64},{16,64},origin,a,b);
    };
    prepare({0,0});
    CHECK(bands.empty());
    b.space = {16,48};
    prepare({0,0});
    CHECK(verticalOpening(a.space,b.space).clearance() == 32);
    CHECK(bands.size() == 2 && bands[0].bottom == 0 && bands[0].top == 16 &&
          bands[1].bottom == 48 && bands[1].top == 64);
    CHECK(bands[0].surface.material == 4 && bands[1].surface.material == 5);
    prepare({32,0});
    CHECK(bands.empty());
    b.space = {-24,96};
    prepare({32,0});
    CHECK(bands.size() == 2 && bands.front().bottom == -24 && bands.back().top == 96);
    b.space = {80,128};
    prepare({0,0});
    CHECK(verticalOpening(a.space,b.space).clearance() == 0);
    CHECK(bands.size() == 1 && bands.front().bottom == 0 && bands.front().top == 64);
    b.space = {0,64,true};
    prepare({0,0});
    CHECK(bands.size() == 1 && bands.front().surface.material == 6);
    a.physical = 9;
    prepare({0,0});
    CHECK(bands.size() == 1 && bands.front().surface.material == 9);

    planes::RegionSet regions;
    CHECK(regions.replace({{{-16,-128},{64,-128},{64,128},{-16,128}},
                           {{64,-128},{128,-128},{128,128},{64,128}}}));
    std::vector<VerticalRange> heights{{0,64},{16,48}};
    std::vector<planes::RegionMaterials> pairs{
        {{nullptr,{1,2,3}},{nullptr,{4,5,6}}},{{nullptr,{7,8,9}},{nullptr,{10,11,12}}}};
    RegionLayer layer{regions,pairs,&heights};
    PreparedRayScene scene;
    View view{{},{128,100,1,0,1,64,32},64,64,scene};
    view.wallAttenuation.ambient = 1;
    bands.clear();
    appendBoundary(bands,{64,-128},{64,128},{},{heights[0]},{heights[1],1,2});
    appendBoundary(bands,{128,-128},{128,128},{},{heights[1],0,0,0,3},{heights[1]});
    MaskedWallLayer walls{scene.walls,nullptr,nullptr,&bands};
    SceneStyle style;
    style.maskedWalls = &walls;
    style.planeRepeat = 64;
    style.wallMaterial = [](const void*, const RayHit& hit) {
        return WallSample{nullptr,0,{static_cast<std::uint8_t>(hit.type*40),0,0}};
    };
    RenderBuffers buffers;
    std::vector<std::uint32_t> pixels;
    CHECK(renderWithRegions(view,style,layer,pixels,buffers));
    const auto sample = [&](int y) { return pixels[y*128+64]; };
    CHECK(sample(50) == 0x780000ff && sample(70) == 0x280000ff && sample(22) == 0x500000ff);
    CHECK(sample(60) == 0x070809ff && sample(39) == 0x0a0b0cff && sample(90) == 0x010203ff);
    CHECK(buffers.depth[50*128+64] == 128 && buffers.depth[70*128+64] == 64);
    auto reference = pixels;
    auto depths = buffers.depth;
    walls.outsideOpening = true; // Applies only to conventional masks.
    RenderWorkers workers(4);
    CHECK(workers.renderWithRegions(view,style,layer,pixels,buffers));
    CHECK(pixels == reference && depths == buffers.depth);
    walls.outsideOpening = false;
    const auto visible = bands.size();
    for (int i = 0; i < 160; ++i)
        appendBoundary(bands,{-16.,double(i)},{-32.,double(i)+1},{},a,b);
    CHECK(bands.size() > 128);
    CHECK(workers.renderWithRegions(view,style,layer,pixels,buffers));
    CHECK(pixels == reference && depths == buffers.depth);
    bands.resize(visible);
    Texture sky{3,1,{{1,1,1},{20,30,40},{50,60,70}}};
    Texture pattern{1,1,{{10,20,30}}};
    std::vector<std::uint8_t> opacity{0};
    layer.backdrop = {&sky,1,2,1,true};
    const auto floor = pairs[0].floor;
    pairs[0].floor = {&pattern,{},&opacity};
    CHECK(workers.renderWithRegions(view,style,layer,pixels,buffers));
    CHECK(sample(90) == 0x323c46ff && sample(50) == reference[50*128+64]);
    opacity[0] = 1;
    CHECK(renderWithRegions(view,style,layer,pixels,buffers));
    CHECK(sample(90) == 0x0a141eff);
    opacity.clear();
    CHECK(!renderWithRegions(view,style,layer,pixels,buffers));
    pairs[0].floor = floor;
    layer.backdrop.first = 2;
    CHECK(!renderWithRegions(view,style,layer,pixels,buffers));
    layer.backdrop = {};
    sprites::Bank bank;
    bank.images.push_back({{2,2,std::vector<Rgb>(4,{0,0,255})},1,2,{1,1,1,1}});
    std::vector<sprites::Instance> objects{{96,0,0,64,0}};
    SpriteLayer sprites{&bank,&objects};
    style.layers = &sprites;
    style.layerCount = 1;
    CHECK(workers.renderWithRegions(view,style,layer,pixels,buffers));
    CHECK(sample(50) == 0x0000ffff && sample(70) == 0x280000ff && sample(65) == 0x070809ff);
    heights[0].floor = 64;
    CHECK(!workers.renderWithRegions(view,style,layer,pixels,buffers));
    heights.clear();
    CHECK(!renderWithRegions(view,style,layer,pixels,buffers));
}
