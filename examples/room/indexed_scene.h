#pragma once
#include <vortex/core/graphics/cell_light.h>
#include <vortex/render/first_person/indexed_columns.h>
#include <vortex/render/first_person/sprites/indexed_billboards.h>
#include <vortex/render/first_person/planes/grid_planes.h>

// Four cell columns. The ceiling, floor, wall and two instances of one
// billboard use the same source textures on both sides of the room.
class IndexedLightScene {
public:
    using Surface=vortex::first_person::IndexedColumnSurface;
    static constexpr int width=4,height=8;
    std::array<std::uint32_t,256> palette{};
    std::array<std::array<std::uint8_t,256>,2> tables{};
    std::array<std::uint8_t,4> texels{1,2,3,4};
    vortex::CellLight light{1,3,2,0,10,210,90};
    vortex::first_person::IndexedColumns columns;
    vortex::first_person::RenderWorkers workers{2};
    IndexedLightScene() {
        auto& image=bank_.images.emplace_back();
        image.texture.width=image.texture.height=64;
        image.indices.assign(4096,0);
        // Only the right half of the two-pixel-wide projected sprite is opaque.
        for (int y=0;y<64;++y) std::fill_n(image.indices.begin()+64*y+32,32,4);
        for (unsigned i=0;i<256;++i) {
            tables[0][i]=i;
            tables[1][i]=i;
        }
        for (unsigned bright=0;bright<2;++bright) {
            const unsigned v=bright ? 210 : 10;
            for (unsigned shape=1;shape<=4;++shape) {
                const auto n=4*bright+shape;
                tables[bright][shape]=n;
                palette[n]=((shape==3 || shape==4 ? v : 0)<<24) |
                           ((shape==1 || shape==4 ? v : 0)<<16) |
                           ((shape==2 || shape==4 ? v : 0)<<8) | 255;
            }
        }
    }
    vortex::IndexedMaterial material(unsigned shape,unsigned bright,const std::uint32_t* colors) const {
        return {&texels[shape],1,1,colors,tables[bright].data()};
    }
    void prepare(bool right) {
        light.x=right ? 3 : 1;
        // Projected native geometry. The two billboards stand in cells 1 and 3.
        constexpr int unit=65536;
        const vortex::sprites::IndexedProjection camera{7*unit/2,5*unit/2,0,unit,width,height,1,1,unit,unit};
        const std::vector<vortex::sprites::IndexedPlacement> placements{
            {3*unit/2,7*unit/2,0},{7*unit/2,7*unit/2,0}};
        vortex::sprites::prepareIndexedBillboards(camera,bank_,placements,std::vector<std::uint32_t>(width,UINT32_MAX),
            [&](auto index,int) {
                const auto& p=placements[index];
                return vortex::sprites::IndexedSpriteStyle{tables[zone(p.x/unit,p.y/unit)].data(),{}};
            },billboards_);
        vortex::sprites::prepareIndexedSpriteSpans(camera,bank_,billboards_,sprites_);
        columns.prepare(width,height,[](int){return 0;},[](int,int)->std::optional<Surface>{return {};},
            [&](int x)->std::optional<Surface> {
                const auto variant=zone(x,3);
                return Surface{{4u+variant,0,&texels[2],1,tables[variant].data()},{3,5,3,0,0,1,0},{}};
            },sprites_.columns);
    }
    void planes(const vortex::first_person::GridPlaneTarget* target,
                vortex::first_person::GridPlaneVisitor visitor=nullptr,void* context=nullptr) {
        using namespace vortex::first_person;
        const int distances[]{65536,65536,65536,65536};
        const GridPlaneView view{4,5,width,height/2,1,2*65536,2*65536,0,65536,1,1,0,1,false,distances};
        const GridPlanePolicy policy{this,[](void* data,int x,int y,int) {
            auto& fixture=*static_cast<IndexedLightScene*>(data);
            const auto v=fixture.zone(x,y);
            return GridPlaneMaterials{0,1,v ? std::optional{0u} : std::nullopt,fixture.material(0,v,fixture.palette.data()),
                                           fixture.material(1,v,fixture.palette.data()),0};
        },nullptr};
        renderGridPlanes(view,policy,scratch_,workers,target,visitor,context);
    }
    std::vector<std::uint32_t> cpu() {
        std::vector<std::uint32_t> pixels(width*height);
        const vortex::first_person::GridPlaneTarget target{pixels.data(),nullptr,material(0,0,palette.data())};
        planes(&target);
        if (!columns.compose(workers,palette,pixels)) throw std::runtime_error("Indexed composition failed");
        return pixels;
    }
private:
    unsigned zone(int x,int y) const {return light.sample(x+.5,y+.5)==210;}
    vortex::sprites::Bank bank_;
    std::vector<vortex::sprites::IndexedBillboard> billboards_;
    vortex::sprites::IndexedSpriteSpans sprites_;
    vortex::first_person::GridPlaneScratch scratch_;
};
