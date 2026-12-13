#pragma once
#include "room.h"
#include <vortex/core/graphics/indexed_layers.h>
#include <vortex/core/graphics/frame_tween.h>
#include <vortex/core/graphics/overlay_frame.h>
#include <vortex/render/first_person/ray_world.h>
#include <vortex/render/first_person/sprites/actor_poses.h>
#include <vortex/render/first_person/walls/wall_catalog.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

// Both backends receive the same camera, materials, world poses and HUD.
class RoomView {
public:
    static constexpr vortex::Rgb wallColor{150,175,195};
    static constexpr int width=128,height=80;
    static constexpr vortex::OverlayLayout layout{width,height,64,40,40,false};

    explicit RoomView(RoomSettings config={}) {
        geometry_.replace([](auto wall) {
            for (auto s:Room::walls) wall(s.a,s.b,s.a.x==5 && s.b.x==5 ? 1 : 0);
        });
        if (config.art!=RoomSettings::Art::bare) {
            materials_.textures.push_back({2,2,{wallColor,{164,175,190},{138,152,177},wallColor}});
            if (config.art==RoomSettings::Art::full) materials_.textures.push_back({1,1,{wallColor}});
            else planes_.ceiling={};
        }
        bank_.images.resize(7);
        bank_.images[0].anchorX=32;
        bank_.images[0].anchorY=64;
        for (int i=0;i<3;++i) {
            bank_.images[i+1]={vortex::Texture{2,2,{{220,170,75},{220,170,75},{60,std::uint8_t(100+i*70),110},{75,80,210}}},
                               1,2,{1,1,1,1}};
            const auto ink=i==0 ? vortex::Rgb{255,240,40} : config.trim;
            bank_.images[i+4]={{2,2,{ink,ink,ink,ink}},1,1,{1,1,1,1}};
        }
        vortex::generateIndexed(panel_.data(),64,64,64,vortex::PixelOrder::columns,
            [](int u,int v){ return (u%8 && v%8) ? 1 : 2; });
        palette_[1]=config.trim;palette_[2]={115,70,30};
        hudPalette_[1]=config.vertical ? 0x080a0fff : 0x0f0b06ff;
        hudPalette_[2]=0x060609ff;
    }
    RoomView(const RoomView&)=delete;

    template<class Render>
    const std::vector<std::uint32_t>& draw(const Room& room,Render render) {
        objects_.clear();
        panelImage_.appendGroup(bank_,0,room.doors,0,objects_,true);
        vortex::sprites::appendActorSprites(bank_,room.actors.size(),
            [&](std::size_t i)->std::optional<vortex::sprites::Instance> {
                const auto& a=room.actors[i];
                return vortex::sprites::Instance{a.position.x+.5,a.position.y+.5,0,.4,1u+a.phase};
            },objects_);
        const vortex::first_person::SpriteLayer layers[]{{&bank_,&objects_},{&bank_,&room.trails}};
        const auto view=geometry_.prepare({.2,1.85,-.06},
            {width,height,.55,1,1.2,0,0,{1,1},150,room.settings.lights ? &room.lighting : nullptr});
        const auto* materials=materials_.textures.empty() ? nullptr : &materials_;
        const vortex::first_person::WallCatalog walls{materials,nullptr,{},wallColor};
        vortex::first_person::SceneStyle style;
        walls.bind(style);
        style.planes=materials ? &planes_ : nullptr;
        style.floorColor=0x070605ff;
        style.ceilingColor=0x060809ff;
        style.planeRepeat=1;
        style.layers=layers;style.layerCount=2;
        return render(view,style,walls,room.settings.hud ? &hud(room) : nullptr);
    }
    const std::vector<std::uint32_t>& draw(const Room& room) {
        return draw(room,[this](const auto& view,const auto& style,const auto&,const auto* overlay)->const auto& {
            if (!vortex::first_person::render(view,style,world_,buffers_)) throw std::runtime_error("Room draw failed");
            const auto* frame=composer_.compose(layout,world_,overlay);
            if (!frame) throw std::runtime_error("HUD draw failed");
            return *frame;
        });
    }
private:
    const std::vector<std::uint32_t>& hud(const Room& room) {
        const vortex::FrameTween travel{int(room.frame),8};
        const std::array<vortex::IndexedPiece,2> pieces{{
            {&marker_,travel.between(2,10),2,room.settings.vertical},
            {&marker_,60-int(room.impacts),2,true}}};
        hud_.setPieces(pieces);
        return hud_.publish(layout.logicalWidth,layout.logicalRows,hudPalette_);
    }
    vortex::first_person::RayWorld geometry_;
    vortex::TextureBank materials_;
    vortex::PlaneBank planes_{{2,1,{{130,115,100},{135,124,111}}},{1,1,{{105,125,155}}}};
    std::array<std::uint8_t,4096> panel_{};
    std::array<vortex::Rgb,256> palette_{};
    vortex::sprites::OpeningImage panelImage_{panel_,palette_};
    vortex::sprites::Bank bank_;
    std::vector<vortex::sprites::Instance> objects_;
    vortex::IndexedRunImage marker_{3,3,{{0,0,3,0},{1,1,1,3},{2,1,1,4}},{1,1,1,2,2}};
    std::array<std::uint32_t,256> hudPalette_{};
    vortex::IndexedLayers hud_{0};
    vortex::OverlayComposer composer_;
    std::vector<std::uint32_t> world_;
    vortex::first_person::RenderBuffers buffers_;
};
