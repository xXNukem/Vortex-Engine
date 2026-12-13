#include "test_check.h"

#include <vortex/core/graphics/indexed_page.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <vector>

namespace {
using namespace vortex;
using vortex_test::check;
using vortex_test::reject;

constexpr char acceptedPage[] = "Invalid palette or page accepted";

void palettes() {
    constexpr auto nearest=ChannelEncoding::nearestSixBits,upper=ChannelEncoding::upperSixBits;
    std::array<std::uint8_t,768> source{};
    for (unsigned i=0;i<source.size();++i) source[i]=std::uint8_t(i%64);
    unsigned differences=0;
    for (unsigned n=0;n<64;++n) {
        const auto a=channelByte(n,nearest),b=channelByte(n,upper);
        check(a==(n*255+31)/63 && b==((n<<2)|(n>>4)) &&
              channelLevel(a,nearest)==n && channelLevel(b,upper)==n,"round-trip six-bit color");
        differences+=a!=b;
    }
    check(differences==10,"number of differing DAC levels");
    for (unsigned n=0;n<256;++n) {
        check(channelByte(n,ChannelEncoding::byte)==n && channelLevel(n,nearest)==(n*63+127)/255 &&
              channelLevel(n,upper)==n/4,"input quantization");
    }
    const auto decoded=palette::decode(source.data(),source.size(),nearest);
    const auto raw=palette::quantize(decoded,nearest);
    auto packed=palette::pack(decoded);
    check(palette::pack(palette::textureColors(decoded))==packed && palette::pack(raw,nearest)==packed,
          "texture, packed and byte table agreement");
    unsigned next=0;
    check(palette::generate(nearest,[&](unsigned i,unsigned c) {
        check(i*3+c==next,"streaming order");
        return source[next++];
    })==packed,"sequential palette");
    auto native=raw;
    const auto original=packed;
    reject([&]{palette::decode(source.data(),767,nearest);}, acceptedPage);
    reject([&]{palette::decode(nullptr,768,nearest);}, acceptedPage);
    reject([&]{palette::update(packed,255,2,nearest,[](auto){return palette::Color{};});}, acceptedPage);
    reject([&]{palette::update(packed,1,2,nearest,[](auto index){
        return palette::Color{1,2,std::uint8_t(index==1 ? 3 : 64)};
    },&native);}, acceptedPage);
    check(native==raw && packed==original,"partial invalid palette published");
    const auto change=[](auto) {return palette::Color{11,24,63};};
    check(palette::update(packed,16,12,upper,change,&native) &&
          !palette::update(packed,16,12,upper,change,&native),"changed palette");
    for (std::size_t i=0;i<256;++i) {
        const bool inside=i>=16 && i<28;
        check(native[i]==(inside ? change(i) : raw[i]) &&
              packed[i]==(inside ? 0x2c61ffffu : original[i]),"palette interval");
    }
}
void pages() {
    // The source is column-major with padding.
    std::uint8_t values[]{0,3,44,1,4,44,2,5};
    IndexedTextureSource source{values,sizeof values,3,2,3,1};
    IndexedPage<unsigned,unsigned> page;
    unsigned builds=0,commands=0,poses=0;
    unsigned color=0,stamp=9,generation=0;
    std::vector<int> list;
    const auto update=[&] {
        return page.update(source,generation,color,stamp,list,[&] {
            ++builds;
            palette::Pixels pixels{};
            for (unsigned i=0;i<256;++i) pixels[i]=i+color;
            return pixels;
        },[&](IndexedCanvas view,int x) {
            ++commands;
            view.fill(x,0,2,2,7);
            return IndexedRect{x,0,x==-2 ? -1 : 2,2};
        },[&](IndexedCanvas view) {
            ++poses;
            view.dot(2,1,stamp);
            return IndexedRect{2,1,1,1};
        });
    };
    using Pixels=std::vector<std::uint32_t>;
    check(update() && page.pixels()==Pixels{0,1,2,3,4,9} && !update(),"initial paint");
    list={-1,2};
    check(update() && page.pixels()==Pixels{7,1,7,7,4,7} && builds==1 && poses==1,"append and clip commands");
    color=10;
    check(update() && page.pixels()==Pixels{17,11,17,17,14,17} && commands==2 && poses==1,"recolor");
    stamp=8;
    check(update() && page.pixels().back()==18 && commands==2 && poses==2,"animate pose");
    list.resize(1);
    check(update() && page.pixels()==Pixels{17,11,12,17,14,18},"restart shorter stream");
    ++generation;
    list={1};
    check(update() && page.pixels()==Pixels{10,17,17,13,17,18},"new base and stamp");
    source.count=7;
    reject(update, acceptedPage);
    source.count=8;
    check(!update(),"invalid source displaced valid page");
    list.push_back(-2);
    reject(update, acceptedPage);
    list.pop_back();
    check(update() && page.pixels()==Pixels{10,17,17,13,17,18},"redraw after command failure");
    page.reset();
    check(update(),"reset retained old generation");
}
}
int main() try {
    palettes();
    pages();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
