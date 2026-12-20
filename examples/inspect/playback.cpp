#include <vortex/render/first_person/scene.h>
#include <vortex/world/level_validation.h>
#include <iostream>
namespace a=vortex::animation;
namespace p=vortex::perspective;
int main() {
    vortex::world::Level l;
    l.name="Client";
    auto s=l.addMaterial("ice",{2,1,{{2,1,0},{35,2,4}}});
    auto t=l.addMaterial("foam",{1,1,{{55,43,22}}});
    std::vector<a::Frame> keys;
    keys.push_back({a::Id(s),100000});
    keys.push_back({a::Id(t),200000});
    a::Options config;
    config.speed=2;
    auto clip=std::make_shared<const a::Clip>(keys,config);
    l.animations.emplace(s,*clip);
    vortex::world::validate(l);
    a::Player player(*clip),other(*clip,.5);
    if(player.current().image!=s || other.current().image!=t)return 1;
    player.pause();
    if(player.advance(1).image!=s)return 2;
    player.play();
    if(player.advance(.05).image!=t)return 3;
    player.restart();player.select(1);player.step(true);
    if(player.current().image!=s)return 4;
    p::Catalog catalog;
    std::vector<p::Tile> tiles;
    for(const auto& image:l.images)tiles.push_back(catalog.append(image.rgb));
    p::Tracks tracks{{1,{clip,tiles}},{2,{clip,tiles,.5}}};
    p::Batch fixed(1),sprites(1);
    fixed[0].tag=1;sprites[0].tag=2;
    p::AnimationBatch batch;
    auto tag=[](const p::Quad& q){return q.tag;};
    batch.bind(tracks,fixed,sprites,tag,tag);
    batch.publish(fixed,sprites,catalog,0);
    if(fixed[0].tile.start!=tiles[0].start || sprites[0].tile.start!=tiles[1].start)return 5;
    std::cout<<"Standalone C++17 OK\n";
}
