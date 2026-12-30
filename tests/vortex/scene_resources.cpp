#include "test_check.h"

#include <vortex/core/graphics/texture_animation.h>
#include <vortex/render/first_person/sprites/image_animation.h>
#include <vortex/render/first_person/sprites/indexed_image_cache.h>
#include <vortex/render/first_person/walls/wall_catalog.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::first_person;
using namespace vortex::sprites;

using vortex_test::check;
using vortex_test::reject;


void leases() {
    IndexedImageCache cache;
    IndexedImageCache::Handle a, b, c, wide;
    std::array<Rgb,256> colors{};
    std::uint8_t data[]{1,2};
    int reads = 0;
    const auto source = [&](int width) {
        ++reads;
        return IndexedImageSource{{data,2,width,1},width,1};
    };
    const auto one = [&] { return source(1); };
    check(cache.resolve(a,colors,one)==0 && cache.resolve(b,colors,one)==1, "live slot evicted");
    cache.beginFrame();
    check(cache.resolve(a,colors,one)==0 && reads==2, "resident image decoded twice");
    cache.beginFrame();
    const auto untouched = cache.bank().imageRevision(0);
    check(cache.resolve(c,colors,one)==1 && cache.bank().imageRevision(0)==untouched, "LRU revision");
    check(cache.resolve(b,colors,one)==0 && reads==4, "stale handle after replacement");
    cache.beginFrame();
    check(cache.resolve(wide,colors,[&] { return source(2); })==2, "incompatible rectangle reused");
    const auto rev = cache.bank().version.value;
    reject([&] { cache.resolve(a,colors,[] { return IndexedImageSource{}; }); });
    check(cache.bank().version.value==rev, "invalid source changed residency");
    cache.clear();
    check(cache.resolve(a,colors,one)==0 && cache.resolve(b,colors,one)==1, "clear reused a token");
}

void slots() {
    using Id=std::optional<int>;
    std::array<Id,5> next{7,{},4,7,9},prior{};
    std::vector<int> reads;
    const auto key=[&](auto i,bool previous){return (previous?prior:next)[i];};
    const auto load=[&](int id)->Id {
        reads.push_back(id);
        if (id==9) return {};
        if (id<0) throw std::invalid_argument("missing resource");
        return id*10;
    };
    auto old=prepareTextureSlots<int>(next.size(),key,load);
    check(reads==std::vector<int>{7,4,9} && old==std::vector<Id>{70,{},40,70,{}},"sparse load");
    reads.clear();
    prior=next;
    next={4,9,7,9,5};
    auto current=prepareTextureSlots<int>(next.size(),key,load,&old);
    check(reads==std::vector<int>{9,5} && current==std::vector<Id>{40,{},70,{},50},"reordered slots");
    old.clear();
    prior=next;
    next[4]=-1;
    reject([&] {
        prepareTextureSlots<int>(next.size(),key,load,&current);
    }, "resource error lost");
    check(current==std::vector<Id>{40,{},70,{},50},"failed transition damaged live slots");
}

Texture strip(int width,std::uint8_t red) {
    return {width,1,std::vector<Rgb>(width,Rgb{red,3,7})};
}

constexpr std::array<Rgb, 256> indexInRed() {
    std::array<Rgb, 256> palette{};
    for (std::size_t i = 0; i < palette.size(); ++i) palette[i] = {std::uint8_t(i), 12, 33};
    return palette;
}

void indexedCatalog() {
    check(!validTexture({65536,65536,{}}),"wrapped texture size accepted");
    constexpr auto palette = indexInRed();
    std::array<std::uint8_t,8> native{10,20,30,40,50,60,70,80};
    TextureBank bank;
    const auto generation=bank.generation.value();
    bank.replaceIndexed(3,palette,[&](auto i)->std::optional<IndexedTextureSource> {
        if (i==0) return IndexedTextureSource{native.data(),4,2,2,2,1};
        if (i==2) return IndexedTextureSource{native.data()+2,6,2,2,1,4};
        return {};
    });
    native.fill(0);
    const auto checkSlots=[&] {
        return bank.generation.value()!=generation && bank.textures.size()==3 &&
            !validTexture(bank.textures[1]) && bank.textures[0].pixels[1].r==30 &&
            bank.textures[0].pixels[2].r==20 && bank.textures[2].pixels[3].r==80;
    };
    check(checkSlots(),"strided slots or borrowed storage");
    const auto live=bank.stamp(0);
    for (auto stride:{std::size_t(7),std::size_t(SIZE_MAX)}) {
        reject([&] {
            bank.replaceIndexed(2,palette,[&](auto i) {
                return IndexedTextureSource{native.data(),native.size(),2,2,1,i?stride:2};
            });
        }, "invalid source stride");
        check(checkSlots() && live==bank.stamp(0),"failed replacement invalidated resident data");
    }
}

void wallResources() {
    TextureBank bank,source;
    bank.textures={strip(6,1),{},strip(2,7)};
    source.textures={strip(2,15),strip(2,25)};
    const auto initial=bank.stamp(0),other=bank.stamp(2);
    WallCatalog walls{&bank,nullptr,{},Rgb{31,0,0}};
    SceneStyle style;
    walls.bind(style);
    const auto sample=[&](double u,double span,std::uint16_t material=0) {
        return style.wallMaterial(style.wallContext,RayHit{1,material,u,span});
    };
    check(sample(1,.5).textureX==2 && sample(1,.51).textureX==3 &&
          sample(.5,1).textureX==3 && sample(std::nextafter(.5,0.),1).textureX==2,"wall texel phase");
    check(!sample(0,1,1).texture && sample(0,1,9).color.r==31 && !sample(0,0).texture,"flat fallback");

    int calls=0;
    bool invalid=false;
    const auto rules=[&](unsigned frame) {
        ++calls;
        return std::array<TexturePlacement,2>{{{0,frame,1,0},{0,1,invalid?5:2,0}}};
    };
    TextureAnimation animation(2,.25);
    check(animation.update(0,bank,source,rules) && calls==1 && !(bank.stamp(0)==initial) &&
          bank.stamp(2)==other,"initial publication and dirty slot");
    const auto red=[&](int x){
        const auto texel=sample((x+.5)/6,1);
        return texel.texture->pixels.at(texel.textureX).r;
    };
    check(red(0)==1 && red(1)==15 && red(2)==25 && red(3)==25 && red(4)==1,"overlap precedence");
    const auto revision=bank.revision;
    check(animation.update(.125,bank,source,rules) && animation.update(0,bank,source,rules) &&
          calls==1 && bank.revision==revision,"unnecessary replay");
    invalid=true;
    check(!animation.update(.125,bank,source,rules) && animation.frame()==0 &&
          bank.revision==revision && red(1)==15,"failed publication not atomic");
    invalid=false;
    check(animation.update(.125,bank,source,rules) && animation.frame()==1 && red(1)==25,"failed retry");
    const auto patch=strip(1,35);
    const TexturePatch edit{1,&patch,0,0};
    check(source.applyPatches(&edit,1) && animation.update(0,bank,source,rules) &&
          red(1)==35 && red(2)==35,"input revision");
    TextureBank replacement;
    replacement.textures={strip(6,4)};
    auto generation=bank.generation.value();
    bank=replacement;
    check(bank.generation.value()!=generation && bank.generation.value()!=replacement.generation.value() &&
          animation.update(0,bank,source,rules) && red(0)==4 && red(1)==35,"same-address replacement");
    check(animation.update(.75,bank,source,rules) && animation.frame()==0 && red(1)==15,"clock wrap");
    const auto overrideTexture=strip(5,42);
    walls.overrideTexture=&overrideTexture;
    walls.policy.columns=[](std::uint16_t,int width){return width/2;};
    check(sample(1,1,99).texture==&overrideTexture && sample(1,1,99).textureX==1,"override width");
    walls.overrideTexture=nullptr;
    walls.policy.slot=[](std::uint16_t,std::size_t)->std::optional<std::size_t>{return 0;};
    check(sample(1,1,99).texture==&bank.textures.front() && sample(1,1,99).textureX==2,"mapped width");
}

void spritesAndPlayback() {
    constexpr auto palette = indexInRed();
    const std::vector<std::vector<std::uint8_t>> planes{{1,2,3,4},{0,7},{9,0}};
    const auto decode=[](const auto& data,auto id) {
        return IndexedImageSource{{data.data(),data.size(),2,id?1:2},6,9};
    };
    Bank bank;
    const auto original=bank.version.value;
    check(bank.appendIndexed(planes,decode,&palette)==0 && bank.version.value!=original &&
          bank.images.front().anchorY==9 && validMaskedImage(bank.images.front()),"indexed loading");
    const auto revision=bank.version.value;
    reject([&] {
        auto broken=planes;
        broken[2].clear();
        bank.appendIndexed(broken,decode,&palette);
    }, "bad record accepted");
    check(bank.images.size()==3 && bank.version.value==revision,"partial append on failure");
    Bank indexed;
    indexed.appendIndexed(planes,decode);
    check(indexed.images[2].indices==planes[2] && indexed.images[2].texture.pixels.empty(),"native indexed data");
    const auto scaled=[&](const auto& data,auto id) {
        auto source=decode(data,id);
        source.outputWidth=3;
        source.outputHeight=2;
        return source;
    };
    check(bank.appendIndexed(planes,scaled,&palette)==3 &&
          bank.images.at(4).indices==std::vector<std::uint8_t>{0,0,7,0,0,7} &&
          bank.images[4].texture.pixels[2].r==7,"descriptor scale");
    auto copy=bank;
    check(copy.version.identity!=bank.version.identity && copy.version.value!=bank.version.value,
          "copied sprite residency");

    SpriteProgram program;
    program.flows={{0,2,0,{{0,0,2},{1,0,2}}}};
    program.patches={{0,1,0,0,{{2,Playback::loop}}}};
    program.ranges={{0,{{3,Playback::reflect},1,8,2,4}},{3,{{3,Playback::loop},2},true}};
    std::vector<Instance> objects{{1,2,8,1,0},{1,3,8,2,4}};
    check(program.compose(bank,0,false) && bank.images[0].indices==std::vector<std::uint8_t>{0,7,3,4},
          "initial transparent overwrite");
    SpritePlayback<std::uint8_t> playback(.25);
    const auto untouched=bank.imageRevision(2);
    playback.update(.25,program,objects,&bank);
    check(objects[0].image==0 && objects[1].image==4 &&
          bank.images[0].indices==std::vector<std::uint8_t>{9,0,3,7} &&
          bank.images[0].texture.pixels[1].r==0 && bank.imageRevision(2)==untouched &&
          bank.imageRevision(0)>untouched,"column, image order or unrelated revision");
    playback.update(.5,program,objects,&bank);
    check(objects[0].image==1 && objects[1].image==5,"relative range or delayed pulse");
    const auto after=bank.version.value;
    playback.update(253*.25,program,objects);
    check(playback.tick()==0 && objects[0].image==0 && objects[1].image==3 &&
          after==bank.version.value,"disabled edits or counter wrap");
    const auto onlyFirst=[](auto image){return image==0;};
    WrappedHeights motion(.25,-2,8,4);
    motion.update(.125,objects,onlyFirst);
    check(objects[0].z==8,"early height update");
    motion.update(.875,objects,onlyFirst);
    check(objects[0].z==0 && objects[1].z==8,"whole-cycle height wrap");
    motion.update(.25,objects,onlyFirst);
    check(objects[0].z==6,"negative height");
}
}

int main() {
    try {
        leases();
        slots();
        indexedCatalog();
        wallResources();
        spritesAndPlayback();
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
