#include "test_check.h"

#include <vortex/render/first_person/indexed_grid.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::first_person;
using vortex_test::check;
using vortex_test::reject;

constexpr int unit=65536;

void projection() {
    GridWallProfile p{8,8,48,1,80*unit,unit/4,32,8};
    for (int scale:{1,2,5}) {
        p.scale=scale;
        for (int size=0;size<=63*scale;++size) {
            const auto halves=p.primary(size);
            const auto& above=halves[0];
            const auto& below=halves[1];
            const int horizon=48*scale;
            const int end=std::min(horizon,size+scale);
            check(above.begin==horizon-end && above.end==horizon &&
                    below.begin==horizon && below.end==horizon+end,"centred primary extent");
            for (int i=0;i<end;++i) {
                const auto top=spanNumerator(above,horizon-1-i)/above.divisor+above.offset;
                const auto bottom=spanNumerator(below,horizon+i)/below.divisor+below.offset;
                check(top>=0 && top<16 && bottom>=16 && bottom<32 && top+bottom==31,
                        "upper and lower sampling disagree");
            }
        }
        check(!p.band(1,0) && !p.band(49*scale,0),"band limits");
    }
    p.scale=1;
    check(p.column(gridMinX,0)==31 && p.column(gridMaxY,65535)==0 &&
            p.column(gridMaxX,65535)==31 && p.column(gridMinY,0)==0,"u orientation");
    auto map=GridWallPolicy{};
    map.transition=[](const void*,int x,int y,int tx,int ty) {
        check(x==4 && y==5 && tx==3 && ty==4,"wrong predecessor");
        return GridBandTransition{false,true};
    };
    int boundary=123;
    const RayCellInterval corner{3,4,0,1,gridMaxX|gridMaxY,0};
    for (bool preserve:{false,true}) {
        p.preserveNegativeCorner=preserve;
        const auto h=gridBandCrossing(p,map,corner,{10*unit,2048},boundary);
        check(h && h->column==(preserve ? 1 : 30) && h->face==gridMaxY &&
                h->depth==10*unit && h->boundary==123,"diagonal band");
        GridWallMaterials materials;
        materials.bandMaterial=[](const void*,const GridBandHit&){return 11u;};
        const auto b=projectGridBand(p,materials,*h,{});
        check(b && b->slot==2 && b->span.offset==3*256+unsigned(h->column)*8,"atlas offset");
        GridWallHit tied{};
        tied.depth=h->depth;
        tied.scale=1;
        check(!projectGridBand(p,materials,*h,tied),"primary scale has priority");
    }
    map.transition=[](const void*,int,int,int,int){return GridBandTransition{true,false};};
    check(!gridBandCrossing(p,map,corner,{900,0},boundary) && boundary==900,"covered boundary");
    auto broken=p;
    broken.width=std::numeric_limits<int>::max();
    reject([&]{gridBandCrossing(broken,map,corner,{10,0},boundary);});
    broken=p;
    broken.texels=std::numeric_limits<int>::min();
    reject([&]{broken.column(gridMinX,0);});
    p.bandRows=7;
    reject([&]{p.validate();});
    p.bandRows=0;
    reject<std::overflow_error>([&]{p.primary(std::numeric_limits<int>::max());});
}

struct Image {
    std::array<std::uint8_t,16> texels{};
    bool missing{};
    static IndexedMaterial image(const void* context,unsigned slot) {
        const auto& self=*static_cast<const Image*>(context);
        if (slot || self.missing) return {};
        return {self.texels.data(),4,4,nullptr};
    }
};

void maskedColumns() {
    // The addressable source includes only the visible row. Emission
    // splitting must clip even without a transparent index.
    {
        IndexedColumns batch;
        const std::uint8_t pixel=1;
        batch.prepare(1,1,[](int){return 0;},
            [](int,std::size_t)->std::optional<IndexedColumnSurface>{return {};},
            [&](int) {
                auto source=ColumnSamples::from(1,&pixel,0,1,{});
                source.emission=&pixel;
                VerticalSpan span{-1,2,0,0,1,1,0};
                span.light={vortex::IndexedRadiance::unit,vortex::IndexedRadiance::unit};
                span.light.enableEmission();
                return IndexedColumnSurface{source,span,{},false};
            },std::vector<std::vector<VerticalSpan>>{});
        int runs=0;
        batch.visit([&](int,const ColumnSamples*,const VerticalSpan& s) {
            check(s.begin==0 && s.end==1 && s.light.emits(),"clipped emission");
            ++runs;
        });
        check(runs==1,"one emission run");
    }
    // Clipping preserves the sampling origin, both for fully opaque source
    // ranges and for a key at either end of the addressed samples.
    for (int count:{4,16}) for (int key:{-1,0,1,3,7}) {
        std::vector<std::uint8_t> indices(count,2);
        if (key>=0 && key<count) indices[key]=0;
        IndexedColumns batch;
        const auto build=[&](unsigned offset) {
            batch.prepare(2,8,[](int){return 0;},[](int,std::size_t)->std::optional<IndexedColumnSurface>{return {};},
                [&](int) {
                    return IndexedColumnSurface{ColumnSamples::from(1,indices.data(),0,count,{}),
                        {-8,3,0,0,1,1,offset},VerticalSpan{3,15,3,4,-1,2,offset},true};
                },std::vector<std::vector<VerticalSpan>>{});
        };
        reject<std::out_of_range>([&]{build(UINT32_MAX);});
        reject<std::out_of_range>([&]{build(unsigned(count-2));});
        build(0);
        std::array<std::array<int,8>,2> visible{};
        batch.visit([&](int x,const ColumnSamples* samples,const VerticalSpan& s) {
            check(samples && s.begin>=0 && s.end<=8,"keyed span escaped viewport");
            for (int y=s.begin;y<s.end;++y) ++visible[x][y];
        });
        constexpr int sequence[]{0,1,2,2,1,1,0,0};
        for (auto& column:visible) for (int y=0;y<8;++y)
            check(column[y]==(sequence[y]!=key),"keyed run phase or overlap");
    }
}
void scene(unsigned threads) {
    RenderWorkers workers(threads);
    IndexedGridFrame frame;
    std::array<std::atomic_bool,24> visible;
    std::vector<GridWallHit> hits;
    constexpr int slopes[]{0,16*unit};
    std::vector<FixedDirection> columns(6,FixedDirection{0,unit,0});
    GridTrace rays{{6,4,4,1,2*unit,unit/2,4,0},{nullptr,
        [](const void*,int x,int) {
            if (x==3) return GridWallCell{2,GridCellShape::quarterInset,true,true};
            return GridWallCell{};
        },[](const void*,int,int,int,unsigned){return 0;}},
        slopes,2,columns,visible.data(),visible.size(),hits};
    std::array<std::uint32_t,256> palette{};
    palette[5]=0x123456ffu;
    palette[7]=0x876543ffu;
    palette[8]=0x556677ffu;
    Image image;
    image.texels.fill(5);
    constexpr int distances[]{unit,unit,unit,unit};
    const GridPlaneView planes{6,4,6,4,1,unit+unit/2,unit+unit/2,0,0,32,4,0,1,false,distances};
    IndexedGridView view{planes,palette,Image::image(&image,0),&image,
        [](const void*,int,int){return GridTiles{-1,-1};},Image::image,{},7};
    const GridWallStyle materials{};
    bool published=false;
    frame.prepare(workers,view,rays,materials,[&](const sprites::GridObjectView& objects) {
        const auto& contacts=objects.hits;
        check(contacts.size()==6 && objects.camera.dx==unit && !objects.camera.dy,"object policy order");
        std::bitset<24> seen;
        rays.publish(seen);
        check(seen.count()==3 && seen[7] && seen[8] && seen[9],"inset visibility");
        std::vector<std::uint32_t> depths;
        primaryDepths(contacts,depths);
        check(depths==std::vector<std::uint32_t>(6,114688),"inset depth");
        published=true;
        std::vector<std::vector<VerticalSpan>> sprites(6);
        sprites[2].push_back({2,5,0,0,0,1,8});
        return sprites;
    });
    check(published && hits[2].face==gridMinX && hits[2].column==1,"inset publication");
    std::vector<std::uint32_t> pixels;
    for (int i=0;i<3;++i) {
        check(frame.render(workers,view,pixels),"compose");
        for (int y=0;y<8;++y) for (int x=0;x<6;++x) {
            const int index=y<2 || y>=6 ? 7 : x==2 && y<5 ? 8 : 5;
            check(pixels.at(y*6+x)==palette[index],"plane/wall/object order");
        }
    }
    for (unsigned index:{255u,256u,257u,287u,288u,1u}) {
        const auto draw=[&]{
            frame.prepare(workers,view,rays,materials,[&](const auto&) {
                std::vector<std::vector<VerticalSpan>> sprites(6);
                sprites[4].push_back({2,4,2,1,-1,2,index});
                return sprites;
            });
        };
        if (index>255) reject<std::out_of_range>(draw);
        else {
            draw();
            check(frame.render(workers,view,pixels) && pixels[16]==palette[index],"palette edge or retry");
        }
    }
    std::bitset<23> tooSmall;
    reject([&]{rays.publish(tooSmall);});
    image.missing=true;
    reject([&]{frame.prepare(workers,view,rays,materials);});
    reject([&]{frame.render(workers,view,pixels);});
    image.missing=false;
    --rays.visibleCount;
    reject([&]{frame.prepare(workers,view,rays,materials);});
    ++rays.visibleCount;
    rays.map.cell=[](const void*,int,int) { return GridWallCell{}; };
    frame.prepare(workers,view,rays,materials);
    std::vector<std::uint32_t> depths;
    primaryDepths(hits,depths);
    check(depths==std::vector<std::uint32_t>(6,UINT32_MAX) &&
            frame.render(workers,view,pixels) && pixels==std::vector<std::uint32_t>(48,palette[7]),
            "stale hit or sprite on retry");
    rays.map.cell=[](const void*,int x,int) {
        return x==2 ? GridWallCell{1,GridCellShape::full,false} : GridWallCell{};
    };
    frame.prepare(workers,view,rays,materials);
    std::bitset<24> seen;
    rays.publish(seen,false);
    check(seen.count()==1 && seen[7],"solids included in free space");
    rays.publish(seen);
    check(seen.count()==2 && seen[7] && seen[8],"solid missing from map");
    rays.map.cell=[](const void*,int,int)->GridWallCell { throw std::runtime_error("missing cell"); };
    reject<std::runtime_error>([&]{frame.prepare(workers,view,rays,materials);});
    reject([&]{frame.render(workers,view,pixels);});
}
}

int main() try {
    projection();
    maskedColumns();
    scene(1);
    scene(4);
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
