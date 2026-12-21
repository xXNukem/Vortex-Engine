#include <vortex/render/first_person/vertical_spans.h>
#include "test_check.h"

#include <vortex/core/graphics/indexed_lighting.h>
#include <vortex/render/first_person/planes/plane_renderer.h>
#include <vortex/render/first_person/scene_renderer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::first_person;
using vortex_test::check;
using vortex_test::reject;
using vortex_test::throws;

void shadeHandles() {
    const std::array<std::array<std::uint8_t,3>,1> levels{{{0,1,2}}};
    const std::array<IndexTranslation,3> translations{};
    const IndexedLighting lights(levels,translations);
    check(lights.withDepthScale(1,2).resolve(0,2).table==1 &&
          lights.resolve(0,2).table==2,"projection-normalized lighting");
    check(throws<std::invalid_argument>([&]{ lights.withDepthScale(1,0); }),"invalid depth ratio");
    check(IndexedShade{{}, nullptr, 3}.handle(4) == 12, "identity shade");
    check(IndexedShade{1, nullptr, 3}.handle(4) == 14, "last resident shade");
    const auto rejected = [](IndexedShade shade, std::size_t slot) {
        return throws<std::out_of_range>([&] { shade.handle(slot); });
    };
    check(rejected({{}, nullptr, 0}, 0), "empty catalog");
    check(rejected({2, nullptr, 3}, 0), "nonresident shade");
    check(rejected({std::numeric_limits<unsigned>::max(), nullptr, 3}, 0), "shade wrapped to identity");
    check(rejected({0, nullptr, 2}, std::numeric_limits<std::size_t>::max()), "slot overflow");
}

void fields() {
    const LightGrid grid{9,3,11,1,0,0,10};
    std::array<std::uint8_t,33> base{};
    base.fill(10);
    for (int row=0; row<3; ++row) base[row*11+9]=base[row*11+10]=255;
    std::array<LightEmitter,2> lamps{{{2,1,1,210,90},{6,1,1,210,90}}};
    IndexedLightField field;
    check(field.sampleWorld(0,0)==255,"missing light");
    const auto row=[&](std::array<std::uint8_t,9> expected) {
        check(field.pixels().size()==27,"published pitch");
        for (int x=0;x<9;++x) {
            check(field.sample(x,1,[]{return 0;})==expected[x],"indexed selector");
            check(field.sampleWorld(x+.5,1.5)==expected[x],"world sample");
        }
    };
    check(field.refresh(1,grid,base.data(),lamps),"new emitter revision");
    row({10,90,210,90,10,90,210,90,10});
    const auto initial=field.pixels();
    std::reverse(lamps.begin(),lamps.end());
    field.publish(grid,base.data(),lamps);
    check(field.pixels()==initial,"order-independent union");
    lamps[0].x=3;
    check(field.refresh(2,grid,base.data(),lamps),"moving emitter");
    row({10,90,210,210,90,10,10,10,10});
    lamps[1].enabled=false;
    check(!field.refresh(2,grid,base.data(),lamps),"revision hit");
    row({10,90,210,210,90,10,10,10,10});
    check(field.refresh(3,grid,base.data(),lamps),"switch off");
    row({10,10,90,210,90,10,10,10,10});
    lamps[0].radius=-1;
    reject([&] {
        field.refresh(4,grid,base.data(),lamps);
    }, "negative radius accepted");
    check(field.current(3),"failure preserves revision");
    row({10,10,90,210,90,10,10,10,10});
    lamps[0]={-1,1,1,210,90};
    check(field.refresh(4,grid,base.data(),lamps),"retry");
    row({90,10,10,10,10,10,10,10,10});
    field.publish(grid,base.data(),std::array<LightEmitter,0>{});
    check(field.pixels()==std::vector<std::uint8_t>(27,10),"empty restores pitched ambient");

    // Ordered selectors may be darker than ambient. Later emitters read
    // earlier neighbours and can veto their complete footprint.
    std::array<int,2> positions{1,2};
    const auto publish=[&] {
        field.publish(base.data(),9,3,11,1,positions.begin(),positions.end(),
            [](int x){return std::pair{x,1};},
            [](auto& value){ if (value==9) return false;value=1;return true; },
            [](auto value){return value-1;});
    };
    publish(); row({9,1,9,10,10,10,10,10,10});
    std::reverse(positions.begin(),positions.end());
    publish(); row({10,9,1,9,10,10,10,10,10});
}

void checkDiagonalEndpoint(double x, unsigned expected, const CellLight& lamp) {
    // A long diagonal ending at x loses the last bit when recorded
    // as a displacement from the far vertex. Test both anchors.
    for (bool reverse:{false,true}) for (bool transpose:{false,true}) {
        const Point nearVertex=transpose ? Point{1.5,x} : Point{x,1.5};
        const Point farVertex=transpose ? Point{.5,-20.} : Point{-20.,.5};
        const auto a=reverse ? nearVertex : farVertex;
        const auto b=reverse ? farVertex : nearVertex;
        PreparedRayScene scene;
        scene.walls.push_back(prepareRaySurface(a,b,{},1,1.));
        const auto hit=castPreparedSceneRay(scene,nearVertex);
        const auto axis=transpose ? hit.world.y : hit.world.x;
        check(axis==x && lamp.sample(axis,1.5)==expected,"diagonal endpoint classification");
    }
}

void checkWallEdge(double x, unsigned expected, const CellLight& lamp, const IndexedLightField& field) {
    // Camera not at the grid origin. Surface order and winning pass
    // are varied independently of the light's location.
    for (bool reverse:{false,true}) for (bool dynamic:{false,true}) {
        const Point origin{.2,1.5};
        const Point a{x,reverse?2.:1.},b{x,reverse?1.:2.};
        PreparedRayScene scene;
        auto& segments=dynamic ? scene.dynamicSurfaces : scene.walls;
        segments.push_back(prepareRaySurface(a,b,origin,0,1.));
        StaticRayGrid grid([&](auto visit){if (!dynamic) visit(a,b);},true);
        View view{{origin.x,origin.y,0},{1,1,1,0,1,8,.5},1,8,scene,&grid,{1,1},150,&lamp};
        const auto hit=castPreparedSceneRay(scene,{1,0});
        check(wallLightGain(view,0,hit)==expected/255.,"selected surface edge");
        check(wallLightGain(view,0,hit.distance)==expected/255.,"depth-only query");
        SceneStyle style;
        style.wallMaterial=[](const void*,const RayHit&){ return WallSample{nullptr,0,{255,255,255}}; };
        RenderBuffers buffers;
        std::vector<std::uint32_t> pixels;
        view.lightField=&field;
        check(render(view,style,pixels,buffers) && (pixels.at(0)>>24)==expected,"grid wall");
    }
}

void limits() {
    const CellLight lamp{3.5,1.5,1,1,10,210,90};
    IndexedLightField field;
    std::array<std::uint8_t,21> ambient{};
    ambient.fill(10);
    field.publish({5,3,7,1,1,0,10},ambient.data(),std::array<LightEmitter,1>{{{2,1,1,210,90}}});
    const unsigned left[]{10,90,210,90},right[]{90,210,90,10};
    for (int i=0;i<4;++i) {
        const double edge=2.+i;
        for (double x:{std::nextafter(edge,-INFINITY),edge,std::nextafter(edge,INFINITY)}) {
            const unsigned expected=x<edge ? left[i] : right[i];
            check(lamp.sample(x,1.5)==expected,"single edge");
            check(field.sampleWorld(x,1.5)==expected,"grid edge");
            checkDiagonalEndpoint(x, expected, lamp);
            checkWallEdge(x, expected, lamp, field);
        }
    }
    const CellLight negative{-1.5,-1.5,1,1,10,210,90};
    check(negative.sample(-1.5,std::nextafter(0.,-1.))==90 && negative.sample(-1.5,0)==10,
          "subtraction cannot absorb interior");
    field.publish({5,3,7,1,-4,-3,10},ambient.data(),std::array<LightEmitter,1>{{{2,1,1,210,90}}});
    check(field.sampleWorld(std::nextafter(0.,-1.),-1.5)==90 && field.sampleWorld(0,-1.5)==10,
          "cell quotient cannot absorb interior");
    for (int step:{-1,1}) {
        const planes::Row line{step>0 ? -4. : 1.,-1.5,step*.125,0,1,false};
        unsigned cursor=0;
        planes::visitLightSpans(line,0,41,{nullptr,&field},[&](int first,int end,unsigned gain) {
            check(first==int(cursor) && end>first && end<=41,"ordered coverage");
            for (int i=first;i<end;++i) {
                const double x=line.x+i*line.stepX;
                const unsigned expected=(x>=-2 && x< -1) ? 210 : (x>=-3 && x<0) ? 90 : 10;
                check(gain==expected,"plane interval");
            }
            cursor=end;
        });
        check(cursor==41,"plane completeness");
    }
}

void roomWall() {
    const Point origin{.2,1.85};
    const CellLight lamp{3.5,1.5,1,1,10,210,90};
    PreparedRayScene room;
    room.walls.push_back(prepareRaySurface({5,0},{5,3},origin,0,1));
    const auto projection=standardProjection(128,80,-.06,.55,1.2);
    const View view{{origin.x,origin.y,-.06},projection.columns,1.,projection.planeAndSpriteFocal,
                    room,nullptr,{1.,1.},150,&lamp};
    int count=0;
    for (int x=0;x<128;++x) {
        const auto ray=columnRay(view.projection,x);
        const auto hit=castPreparedSceneRay(room,ray);
        if (!std::isfinite(hit.distance)) continue;
        ++count;
        check(hit.world.x==5 && wallLightGain(view,x,hit.distance)==10./255.,"lateral frame nine");
    }
    check(count>50,"lateral coverage");
}

void quantization() {
    std::vector<std::uint32_t> pixels(1);
    for (unsigned gain=0;gain<256;++gain) for (unsigned channel=0;channel<256;++channel) {
        const Rgb c{std::uint8_t(channel),0,0};
        rasterizeWallColumn(pixels,1,1,0,1,{0,1,1,0,1},nullptr,0,c,nullptr,{1,1},gain/255.);
        const auto expected=channel*gain/255;
        check((pixels[0]>>24)==expected && scaleLight(c,gain).r==expected,"exact byte product");
    }
    const Rgb gray{85,85,85};
    Texture texture{1,74,std::vector<Rgb>(74,gray)};
    pixels.resize(100);
    rasterizeWallColumn(pixels,1,100,0,1,{0,100,1,0,100},&texture,0,{},nullptr,{1,1},147./255.);
    check(pixels==std::vector<std::uint32_t>(100,0x313131ffu),"cached row quantization");
    rasterizeWallColumn(pixels,1,100,0,1,{0,100,1,0,100},&texture,0,{},nullptr,{.2,700});
    check(pixels==std::vector<std::uint32_t>(100,rgbaPixel(gray,distanceShade(1))),"legacy attenuation");
}
}
int main() try {
    const SpanLight rgb{0x800000,0x000080};
    check(rgb.apply(0x404040ff,0,3)==0xa04040ff,"first sample");
    check(rgb.apply(0x404040ff,1,3)==0x704070ff,"interpolated RGB");
    check(rgb.apply(0x404040ff,2,3)==0x4040a0ff,"last sample");
    check(SpanLight{}.apply(0xfca601ff,0,1)==0xfca601ff,"absent irradiance");
    std::vector<first_person::VerticalSpan> strips;
    first_person::appendMaskedSpan(strips,{0,5,0,0,1,1,0,rgb},0,5,[](auto n){ return n!=2; });
    check(strips.size()==2 && strips[0].light.last==0x600020 && strips[1].light.first==0x200060,
          "cutouts must not restart the light gradient");
    shadeHandles();
    fields();
    limits();
    roomWall();
    quantization();
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
