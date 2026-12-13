#pragma once
#include <vortex/render/first_person/indexed_grid.h>
#include <vortex/core/graphics/color.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

// A second projection profile for indexed scenes. Four parallel east or
// west rays see a narrow lintel, a solid wall and a keyed panoramic sky.
// The same image slots and atlas serve both directions.
class GridScene {
    static constexpr int unit=65536;
    using View=vortex::first_person::IndexedGridView;
public:
    static constexpr int width=4,height=16;
    vortex::first_person::RenderWorkers workers{2};
    vortex::first_person::IndexedGridFrame frame;
    std::vector<vortex::first_person::GridWallHit> hits;
    GridScene() {
        images_[0].fill(1);
        images_[4].fill(2);
        for (int row=0;row<8;++row) {
            images_[1][44+row]=std::uint8_t(5+row);
            images_[2][24+row]=std::uint8_t(10+row);
            images_[2][32+row]=std::uint8_t(20+row);
        }
        images_[2][29]=0; // A masked hole exposes the clear index.
        for (unsigned i=0;i<256;++i) {
            colors_[i]=vortex::packOpaqueRgb(i,255-i,i);
            translations_[0][i]=std::uint8_t(i+32);
        }
    }
    vortex::IndexedLighting tables() const { return {selectors_,translations_}; }
    vortex::IndexedMaterial image(unsigned slot) const {
        return {images_.at(slot).data(),8,8,colors_.data()};
    }
    View prepare(bool reverse) {
        using namespace vortex::first_person;
        static constexpr int slopes[]{0,8*unit};
        static constexpr int distances[]{unit,unit,unit,unit,unit,unit,unit,8*unit};
        directions_.assign(width,reverse ? FixedDirection{4,-unit,0} : FixedDirection{0,unit,0});
        const GridWallProfile profile{6,5,height/2,1,6*unit,unit/4,8,4};
        const auto lighting=tables().withCells(nullptr,[](const void*,int x,int) {
            return std::uint8_t(x==2 ? 0 : 1);
        });
        const GridWallPolicy map{nullptr,[](const void*,int x,int) {
            return x==1 || x==4 ? GridWallCell{1,GridCellShape::full,false} : GridWallCell{};
        },[](const void*,int,int,int,unsigned){return 2;},
        [](const void*,int x,int,int next,int){return GridBandTransition{false,x==2 && next==3};},lighting};
        const GridTrace trace{profile,map,slopes,2,directions_,visible_.data(),visible_.size(),hits};
        const GridPlaneView camera{6,5,width,height/2,1,(reverse ? 4 : 1)*unit+unit/2,2*unit+unit/2,
                                   0,0,64,8,0,1,false,distances};
        View view{camera,colors_,image(4),this,[](const void*,int,int){return GridTiles{0,3};},
            [](const void* ctx,unsigned slot){return static_cast<const GridScene*>(ctx)->image(slot);}};
        const GridWallStyle walls{[](const void*,const GridBandHit&){return 3u;}};
        frame.prepare(workers,view,trace,walls);
        return view;
    }
    // Literal native rows from separate ray geometry. The west face and
    // east lintel borrow cell 2's translation. The sky is never translated.
    std::vector<std::uint32_t> reference(bool reverse) const {
        constexpr int east[]{0,2,37,38,39,10,11,12,0,16,17,33,33,33,33,0};
        constexpr int west[]{0,2,2,2,2,52,53,54,57,58,59,1,1,1,1,0};
        std::vector<std::uint32_t> result;
        for (int y=0;y<height;++y)
            result.insert(result.end(),width,colors_[reverse ? west[y] : east[y]]);
        return result;
    }
private:
    std::array<std::array<std::uint8_t,64>,5> images_{};
    std::array<std::uint32_t,256> colors_{};
    std::array<std::array<std::uint8_t,1>,1> selectors_{};
    std::array<vortex::IndexTranslation,1> translations_{};
    std::array<std::atomic_bool,30> visible_{};
    std::vector<vortex::first_person::FixedDirection> directions_;
};
