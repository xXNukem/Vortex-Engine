#include "vortex/effects/decal.h"
#include "vortex/render/first_person/render_workers.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::first_person;
using vortex::effects::Decal;

struct Fixture {
    PreparedRayScene scene;
    ColumnProjection projection{320,200,1,0,0.7,160,120};
    RenderBuffers buffers;
    std::vector<std::uint32_t> pixels;
    decals::Material materials[2]{{{240,45,20},{80,10,5},255},
                                  {{20,240,40},{4,60,10},255}};
    SceneStyle style{};
    View view;
    explicit Fixture(double wall) : view{{0,0,0},projection,256,160,scene,nullptr}
    {
        scene.walls.push_back(prepareRaySurface({wall,-2000},{wall,2000},
                                                {0,0},1,1.0));
        style.ceilingColor=packOpaqueRgb(20,23,32);
        style.floorColor=packOpaqueRgb(45,39,34);
        style.decalMaterials=materials;
        style.decalMaterialCount=2;
    }
    std::vector<std::uint32_t> draw(const std::vector<Decal>& marks, bool threaded=false)
    {
        auto frameStyle = style;
        frameStyle.decals = &marks;
        if (threaded) {
            RenderWorkers workers(4);
            if (!workers.render(view, frameStyle, pixels, buffers))
                throw std::runtime_error("Worker decal render failed");
        } else if (!render(view, frameStyle, pixels, buffers)) {
            throw std::runtime_error("Serial decal render failed");
        }
        return pixels;
    }
};

std::size_t changed(const std::vector<std::uint32_t>& a,
                    const std::vector<std::uint32_t>& b)
{
    assert(a.size()==b.size());
    std::size_t count=0;
    for (std::size_t i=0;i<a.size();++i) count+=a[i]!=b[i];
    return count;
}

Decal mark(effects::Surface surface, effects::Vec3 position,
           effects::Vec3 normal, double width, double height,
           unsigned material=0, unsigned variation=0)
{
    Decal d;
    d.surface=surface;d.point=position;d.normal=normal;
    d.width=width;d.height=height;
    d.material=material;d.variation=variation;
    d.shape=effects::MarkShape::Splash;d.rotation=0.37;
    return d;
}
}

int main()
{
    {
        Fixture f(120);
        const std::vector<Decal> empty;
        const auto plain=f.draw(empty);
        const auto marked=f.draw({mark(effects::Surface::Wall,{120,0,128},{-1,0,0},125,110)});
        assert(changed(plain,marked)>100);
        // Turning decals off must have no residual effect even with reused buffers.
        const auto cleared = f.draw(empty);
        assert(plain == cleared);
        const auto invalid=f.draw({mark(effects::Surface::Wall,{120,0,128},{-1,0,0},-10,110)});
        assert(invalid==plain);
    }
    {
        Fixture f(75); // Front wall hides a stain at world x=120.
        const auto plain=f.draw({});
        const auto occluded=f.draw({mark(effects::Surface::Wall,{120,0,128},{-1,0,0},125,110)});
        assert(plain==occluded);
    }
    {
        Fixture f(950);
        const auto plain=f.draw({});
        const auto floor=f.draw({mark(effects::Surface::Floor,{345,0,0},{0,0,1},160,160,1)});
        assert(changed(plain,floor)>20);
        const auto ceiling=f.draw({mark(effects::Surface::Ceiling,{345,0,256},{0,0,-1},160,160)});
        assert(changed(plain,ceiling)>20);
    }
    {
        Fixture f(400);
        std::vector<Decal> marks;
        for (unsigned i=0;i<80;++i) {
            auto d=mark(effects::Surface::Wall,{400,((i*37)%120)-60.0,100+(i%5)*10.0},
                        {-1,0,0},110,105,i%2,i);
            d.rotation=i*.17;
            d.shape=effects::MarkShape(i%3);
            marks.push_back(d);
        }
        const auto serial=f.draw(marks);
        const auto parallel=f.draw(marks,true);
        assert(serial==parallel);
    }
    // Shapes and seed variations must actually produce different masks;
    // merely rotating an ellipse is not sufficient.
    {
        Fixture f(180);
        auto a=mark(effects::Surface::Wall,{180,0,125},{-1,0,0},120,120);
        a.rotation=0; a.variation=1; a.shape=effects::MarkShape::Splash;
        const auto first=f.draw({a});
        a.variation=5;
        const auto other=f.draw({a});
        assert(changed(first,other)>25);
        a.shape=effects::MarkShape::Streak;
        const auto streak=f.draw({a});
        assert(changed(first,streak)>25);
        const auto parallel = f.draw({a}, true);
        assert(streak == parallel);
    }
    // Wall decals are one-sided: a hit on one face never paints the reverse.
    // Exercise accumulated and legacy decals, including parallel projection.
    {
        Fixture f(120);
        const auto plain=f.draw({},false);
        if (plain.empty()) return 1;
        for (bool accumulated:{false,true}) {
            auto front=mark(effects::Surface::Wall,{120,0,128},{-1,0,0},96,96);
            front.rotation=0;
            if (accumulated) {
                front.stain=std::make_shared<effects::StainLayer>();
                auto& layer=*front.stain;
                for (auto& texel:layer.texels) texel={0,180,3};
                layer.left=layer.top=0;
                layer.right=layer.bottom=effects::StainLayer::resolution;
                ++layer.revision;
            }
            auto back=front;
            back.normal={1,0,0};
            // Opposite paint is independent and uses a contrasting palette entry.
            back.material=1;
            if (accumulated) {
                back.stain=std::make_shared<effects::StainLayer>(*front.stain);
                for (auto& texel:back.stain->texels) texel.material=1;
                ++back.stain->revision;
            }
            const auto painted=f.draw({front},false);
            if (accumulated) {
                // Conservative bounds that cover the full layer must produce
                // the same pixels when expanded for sampling at the edges.
                auto wide = front;
                wide.stain = std::make_shared<effects::StainLayer>(*front.stain);
                wide.stain->left = wide.stain->top = std::numeric_limits<int>::min();
                wide.stain->right = wide.stain->bottom = std::numeric_limits<int>::max();
                const auto expanded = f.draw({wide});
                assert(expanded == painted);
            }
            if (painted.empty() || painted==plain || f.draw({back},false)!=plain ||
                f.draw({back,front},false)!=painted) return 1;
            std::vector<Decal> mixed(130,back);
            mixed.insert(mixed.begin()+65,front);
            if (f.draw(mixed,true)!=painted || f.draw(mixed,false)!=painted ||
                f.draw(std::vector<Decal>(130,back),true)!=plain) return 1;
            // Attached door leaves have the same normal contract.
            front.attached=back.attached=true;
            if (f.draw({front,back},true)!=painted || f.draw({back},true)!=plain) return 1;
        }
    }
    return 0;
}
