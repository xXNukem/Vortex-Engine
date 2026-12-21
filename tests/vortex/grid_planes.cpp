#include "test_check.h"

#include <vortex/render/first_person/planes/grid_planes.h>
#include <vortex/render/first_person/raycast/tabulated_projection.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace vortex;
using namespace vortex::first_person;

namespace {
using vortex_test::check;
using vortex_test::throws;

void projection() {
    check(perspectiveFocal(16,90)==8 && perspectiveOffsets(8,4,1024).front()==512 &&
          perspectiveOffsets(8,4,1024)[4]==0,"rectilinear projection");
    check(throws<std::invalid_argument>([]{perspectiveFocal(8,180);}),"invalid lens");
    std::int32_t quarter[]{0,65536};
    const int offsets[]{-1,0,0,1};
    const auto columns=tableColumns(quarter,2,offsets,4,2,0);
    check(columns.front().heading==7 && columns[1].heading==7 && columns[2].heading==0 &&
            columns[4].heading==0 && columns.back().heading==1,"anchored table interpolation");
    check(columns.front().dx==65536 && columns.front().dy==0,"quarter reflection");
    const int slopes[]{0,32769};
    const auto grid=projectGridColumns(slopes,2,32768,32768,{{7,65536,-3}}).front();
    check(grid.x.depth_step==65538 && grid.x.first_depth==32769 &&
            grid.x.coordinate(1)==16383,"negative multiply or positive-direction complement");
    const GridProjection inset{{0,1,100,11,19000,-7},{0,1,100,13,17000,7}};
    check(inset.simultaneous(1,1) && !inset.simultaneous(2,2),"integer corner tie");
    RayCellInterval cell{1,1,0,1,gridMinY,0};
    const auto perpendicular=inset.crossing(cell,gridMinX,true);
    check(perpendicular.depth==105 && perpendicular.coordinate==5230,"inset truncation");
    cell.entryFaces|=gridMinX;
    check(inset.crossing(cell,gridMinX,true).coordinate==0,"corner inset coordinate");
    const CrossingAxis diagonal{0,1,32768,65536,0,65536};
    RenderWorkers workers(1);
    int visits=0;
    visitProjectedCells(workers,3,3,{{diagonal,diagonal}},
        [](void* context,std::size_t,const ProjectedCell& projected) {
            ++*static_cast<int*>(context);
            if (!projected.cell.entryFaces) return true;
            const auto hit=projected.surface(GridCellShape::quarterInset);
            check(projected.cell.x==1 && projected.cell.y==1 && hit && hit->face==gridMinY &&
                    hit->sample.depth==49152 && hit->sample.coordinate==0,"diagonal surface");
            return false;
        },&visits);
    check(visits==2,"blocking cell ends traversal");
}

struct Scene {
    std::array<std::uint8_t,4> pattern{{0,1,2,3}};
    std::array<std::uint8_t,2> sky{{4,5}};
    std::array<std::uint8_t,256> lut{};
    std::array<std::uint32_t,256> colors{};
    bool missing=false;
    bool emissive=false;
};
GridPlaneMaterials resolve(void* ctx,int x,int,int) {
    const auto& s=*static_cast<Scene*>(ctx);
    if (s.missing) throw std::out_of_range("absent material");
    if (x==2) return {-1,-1,{}, {},{},777};
    IndexedMaterial floor{s.pattern.data(),4,1,s.colors.data(),s.lut.data()};
    auto ceiling=floor;
    static constexpr std::uint8_t emission[]{1,1,1,1};
    if (s.emissive) floor.emission=emission;
    ceiling.key=0;
    return {1,2,{},floor,ceiling,0};
}
bool covered(void*,int col,int) { return col!=1; }
void planes() {
    Scene s;
    for (unsigned i=0;i<256;++i) {
        s.colors[i]=i*256+255;
        s.lut[i]=static_cast<std::uint8_t>(i);
    }
    s.lut[0]=3;
    const int distance=65536;
    GridPlaneView view{8,8,4,1,1,131072,131072,0,65536,2,4,0,2,true,&distance};
    GridPlanePolicy policy{&s,resolve,covered};
    RenderWorkers workers(2);
    GridPlaneScratch scratch;
    std::array<std::uint32_t,32> pixels{};
    std::array<std::uint8_t,16> mask{};
    GridPlaneTarget target{pixels.data(),mask.data(),{s.sky.data(),2,1,s.colors.data()}};
    renderGridPlanes(view,policy,scratch,workers,&target);
    check(pixels[0]==1279 && pixels[1]==0 && pixels[2]==777 && pixels[3]==777 &&
            pixels[4]==1023 && pixels[5]==0 && mask[0]==1,"native paired coverage/key");
    s.emissive=true;
    IndexedRadiance radiance{nullptr,[](const void*,Receiver,int,int,unsigned,double,double) {return 0x808080u;}};
    radiance.exposure=true;
    policy.lighting=IndexedLighting{}.withRadiance(radiance);
    pixels.fill(0);
    mask.fill(0);
    renderGridPlanes(view,policy,scratch,workers,&target);
    check(pixels[0]==1279 && pixels[4]==255 && mask[0]==1,"emissive floor and keyed ceiling");
    policy.lighting={};
    s.emissive=false;
    const std::vector<int> cols{-1,0},ys{0};
    view.panoramaColumns=&cols;
    view.panoramaRows=&ys;
    view.panoramaPeriod=2;
    renderGridPlanes(view,policy,scratch,workers,&target);
    check(pixels[0]==1535,"wrapped sky");
    view.panoramaColumns=&ys;
    check(throws<std::invalid_argument>([&]{renderGridPlanes(view,policy,scratch,workers,&target);}),"short sky table");
    view.panoramaColumns=view.panoramaRows=nullptr;
    view.panoramaPeriod=0;
    view.scale=2;
    pixels.fill(0);
    renderGridPlanes(view,policy,scratch,workers,&target);
    check(pixels[0]==1279 && pixels[1]==0 && pixels[2]==767 && pixels[3]==1023 &&
            pixels[4]==777 && pixels[24]==1023 && pixels[26]==767,
            "physical row phase through occlusion");
    std::vector<GridPlaneInterval> rows[2];
    renderGridPlanes(view,policy,scratch,workers,nullptr,[](void* p,const GridPlaneInterval& s) {
        static_cast<std::vector<GridPlaneInterval>*>(p)[s.row].push_back(s);
    },rows);
    check(rows[1].size()==3 && rows[1][0].begin==0 && rows[1][0].end==1 &&
            rows[1][1].begin==2 && rows[1][1].end==4 && rows[1][1].uv.u==131072 &&
            rows[1][0].uv.du==65536 && rows[1][2].skyUV.u==65536,
            "prepared GPU intervals and panorama phase");
    const int tinyDepth=1;
    const auto scaledView=view;
    view.scale=1;
    view.panoramaGroup=1;
    view.x=65536;
    view.distances=&tinyDepth;
    renderGridPlanes(view,{&s,resolve,nullptr},scratch,workers,&target);
    check(pixels[0]==1279 && pixels[1]==1535 && pixels[2]==1279 && pixels[3]==1535,
            "stationary row and panorama advancing within native pair");
    std::vector<std::int32_t> sky;
    std::vector<GridPlaneInterval> mapped;
    renderGridPlanes(view,{&s,resolve,nullptr,{},&sky},scratch,workers,nullptr,
        [](void* data,const GridPlaneInterval& span) {
            static_cast<std::vector<GridPlaneInterval>*>(data)->push_back(span);
        },&mapped);
    check(sky==std::vector<std::int32_t>{0,65536,131072,196608} &&
          mapped.size()==2 && mapped[0].end==2 && !mapped[0].uv.du,"sky map across paired spans");
    view=scaledView;
    s.missing=true;
    for (bool visiting:{false,true}) {
        const bool rejected = throws<std::out_of_range>([&] {
            renderGridPlanes(view,policy,scratch,workers,visiting ? nullptr : &target,
                visiting ? +[](void*,const GridPlaneInterval&){} : nullptr);
        });
        check(rejected,"material resolution failure");
    }
    s.missing=false;
    renderGridPlanes(view,policy,scratch,workers,&target);
}
}
int main() {
    try { projection(); planes(); }
    catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
