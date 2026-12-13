#include "vortex/effects/decal.h"
#include "vortex/render/first_person/render_workers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::effects;
using namespace vortex::first_person;

void require(bool ok) { if (!ok) throw std::runtime_error("decal multithread parity failed"); }

void concurrentViews() {
    // At depth 64 the focal length is also 64. Wall patches centered at
    // world Y=+32 and -32 cover columns 32 and 96, respectively.
    PreparedRayScene scene;
    scene.walls.push_back(prepareRaySurface({64,-128},{64,128},{0,0},0,1.0));
    auto pair = std::make_shared<std::array<StainLayer, 2>>();
    std::vector<Decal> marks(2);
    for (unsigned i = 0; i != 2; ++i) {
        auto& layer = (*pair)[i];
        layer.left = layer.top = 0;
        layer.right = layer.bottom = StainLayer::resolution;
        layer.revision = 8;
        layer.texels.fill({i, 255, 3});
        auto& mark = marks[i];
        mark.surface = Surface::Wall;
        mark.point = {64, i == 0 ? 32.0 : -32.0, 32};
        mark.normal = {-1,0,0};
        mark.width = mark.height = 24;
        // A single owner can contain two distinct live layers with equal revisions.
        mark.stain = std::shared_ptr<StainLayer>(pair, &layer);
    }
    // Independent ownership tokens can also alias the very same object.
    // The pair keeps it alive until both jobs have joined.
    auto third=marks[0];
    third.point.y=0;
    third.stain=std::shared_ptr<StainLayer>(marks[0].stain.get(),[pair](StainLayer*) {});
    marks.push_back(third);
    const decals::Material palettes[2][2] = {
        {{{255,0,0},{255,0,0},255}, {{0,255,0},{0,255,0},255}},
        {{{0,0,255},{0,0,255},255}, {{255,255,255},{255,255,255},255}}
    };
    constexpr std::uint32_t expected[2][2] = {
        {0xff0000ffu,0x00ff00ffu}, {0x0000ffffu,0xffffffffu}
    };
    std::promise<void> start;
    const auto gate = start.get_future().share();
    auto draw = [&](unsigned i) {
        RenderWorkers pool(2);
        RenderBuffers buffers;
        const int h = i == 0 ? 64 : 96;
        const View view{{0,0,0},{128,h,1,0,1,64,32},64,64,scene,nullptr};
        SceneStyle style{};
        style.decalMaterialCount = 2;
        style.decals = &marks;
        std::vector<std::uint32_t> pixels;
        gate.wait();
        for (unsigned frame = 0; frame < 16; ++frame) {
            // Exercise a cache hit and a palette change on each context.
            const auto variant = (i + frame / 2) % 2;
            style.decalMaterials = palettes[variant];
            require(pool.render(view,style,pixels,buffers));
            require(pixels.at(h / 2 * 128 + 32) == expected[variant][0]);
            require(pixels.at(h / 2 * 128 + 64) == expected[variant][0]);
            require(pixels.at(h / 2 * 128 + 96) == expected[variant][1]);
        }
    };
    auto first = std::async(std::launch::async, draw, 0);
    std::future<void> second;
    try {
        second = std::async(std::launch::async, draw, 1);
    } catch (...) {
        // The first future joins on destruction. Let its worker leave gate.wait().
        start.set_value();
        throw;
    }
    start.set_value();
    first.get();
    second.get();
}

}

int main()
{
    concurrentViews();
    PreparedRayScene scene;
    scene.walls.push_back(prepareRaySurface({180,-2000},{180,2000},{0,0},1,1.0));
    const ColumnProjection projection{320,200,1,0,0.7,160,120};
    View view{{0,0,0},projection,256,160,scene,nullptr};
    decals::Material materials[2]{{{240,45,20},{80,10,5},255},
                                  {{20,240,40},{4,60,10},200}};
    std::vector<Decal> marks;
    marks.reserve(256);
    for (unsigned i=0;i<240;++i) {
        Decal d;
        d.surface=Surface::Wall;
        d.point={180.0,double((i*37)%140)-70.0,98.0+double(i%7)*7};
        d.normal={-1,0,0};
        d.width=d.height=96;
        d.material=i%2;
        d.rotation=0;
        d.stain=std::make_shared<StainLayer>();
        auto& layer=*d.stain;
        layer.revision=1;layer.left=2;layer.right=30;layer.top=3;layer.bottom=29;
        for (int y=3;y<29;++y) for (int x=2;x<30;++x) {
            auto& texel=layer.texels[std::size_t(y)*32+x];
            if ((unsigned(x)+unsigned(y)+i)%4==0) continue;
            texel.coverage=std::uint8_t(100+(unsigned(x)*7+unsigned(y)+i)%145);
            texel.material=(unsigned(x)+i)%2;
            texel.shade=std::uint8_t((unsigned(y)+i)%8);
        }
        marks.push_back(std::move(d));
    }
    marks.push_back(marks.front()); // same stain shared across visible decals
    SceneStyle style{};
    style.ceilingColor=packOpaqueRgb(20,23,32);
    style.floorColor=packOpaqueRgb(45,39,34);
    style.decalMaterials=materials;style.decalMaterialCount=2;
    style.decals=&marks;
    RenderWorkers workers(4);
    RenderBuffers serialBuffers, workerBuffers;
    const auto draw=[&](bool threaded) {
        std::vector<std::uint32_t> pixels;
        auto& buffers = threaded ? workerBuffers : serialBuffers;
        require(threaded ? workers.render(view,style,pixels,buffers)
                         : render(view,style,pixels,buffers));
        return pixels;
    };
    const auto original=draw(false);
    require(draw(true)==original); // rebakes all 240 layers on the worker pool
    require(draw(true)==original); // cached layers are reused
    // Palette and tile revision changes must invalidate the baked colors.
    materials[0].primary.r=87;
    marks[0].stain->texels[5*32+5].coverage=255;
    ++marks[0].stain->revision;
    const auto updated=draw(false);
    require(draw(true)==updated);
    require(draw(false)==updated);
    require(updated!=original);
    style.decals=nullptr;
    require(draw(true)!=original);
}
