#pragma once
#include "room.h"
#include <vortex/render/first_person/scene_renderer.h>
#include <vortex/render/first_person/sprites/indexed_billboards.h>

// A stationary observer looking east through the room. One world unit per
// cell. Door, light and actor placements are read from the current instant.
class RoomView {
public:
    static constexpr vortex::Rgb wallColor{150,175,195};
    static constexpr int width=128,height=80;
    RoomView() {
        const vortex::Point origin{camera_.x,camera_.y};
        const auto wall=[&](vortex::Point a,vortex::Point b) {
            geometry_.walls.push_back(vortex::prepareRaySurface(a,b,origin,0,1));
        };
        wall({0,0},{5,0});wall({5,0},{5,3});wall({5,3},{0,3});wall({0,3},{0,0});
        wall({1,1},{2,1});wall({2,1},{2,0});wall({1,0},{1,1});
        bank_.images.resize(4);
        bank_.images[0].anchorX=32;
        bank_.images[0].anchorY=64;
        for (int i=0;i<3;++i)
            bank_.images[i+1]={vortex::Texture{2,2,{{220,170,75},{220,170,75},{60,std::uint8_t(100+i*70),110},{75,80,210}}},
                               1,2,{1,1,1,1}};
        for (unsigned u=0;u<64;++u) for (unsigned v=0;v<64;++v)
            panel_[u*64+v]=(u%8 && v%8) ? 1 : 2;
        palette_[1]={210,140,75};palette_[2]={115,70,30};
    }
    RoomView(const RoomView&)=delete;
    template<class Render>
    const std::vector<std::uint32_t>& draw(const Room& room,Render render) {
        const auto opening=room.leaf();
        panelImage_.present(bank_,0,opening,true);
        std::vector<vortex::sprites::Instance> objects;
        for (auto cell:room.leaves) objects.push_back({cell.x+.5,cell.y+.5,0,1,0});
        for (const auto& actor:room.actors)
            objects.push_back({actor.position.x+.5,actor.position.y+.5,0,.4,1u+actor.phase});
        const vortex::first_person::SpriteLayer layer{&bank_,&objects};
        const auto projection=vortex::first_person::standardProjection(width,height,camera_.angle,.55,1.2);
        const vortex::first_person::View view{camera_,projection.columns,1.,projection.planeAndSpriteFocal,
                                             geometry_,nullptr,{1.,1.},150,&room.light};
        vortex::first_person::SceneStyle style;
        style.planes=&planes_;style.planeRepeat=1;
        style.layers=&layer;style.layerCount=1;
        style.wallMaterial=[](const void*,const vortex::RayHit&) {
            return vortex::first_person::WallSample{nullptr,0,wallColor};
        };
        return render(view,style);
    }
    const std::vector<std::uint32_t>& draw(const Room& room) {
        return draw(room,[this](const auto& view,const auto& style)->const auto& {
            if (!vortex::first_person::render(view,style,pixels_,buffers_)) throw std::runtime_error("Room draw failed");
            return pixels_;
        });
    }
private:
    vortex::CameraPose camera_{.2,1.85,-.06};
    vortex::PreparedRayScene geometry_;
    vortex::PlaneBank planes_{{2,1,{{130,115,100},{135,124,111}}},{1,1,{{105,125,155}}}};
    std::array<std::uint8_t,4096> panel_{};
    std::array<vortex::Rgb,256> palette_{};
    vortex::sprites::OpeningImage panelImage_{panel_,palette_};
    vortex::sprites::Bank bank_;
    std::vector<std::uint32_t> pixels_;
    vortex::first_person::RenderBuffers buffers_;
};
