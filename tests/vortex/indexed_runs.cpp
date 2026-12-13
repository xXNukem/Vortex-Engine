#include "test_check.h"

#include <vortex/core/math/random.h>
#include <vortex/core/graphics/indexed_layers.h>
#include <vortex/core/graphics/indexed_blit.h>

#include <array>
#include <climits>
#include <cstdint>
#include <exception>
#include <iostream>
#include <vector>

namespace {
using namespace vortex;
using vortex_test::check;
using vortex_test::reject;

constexpr char acceptedRuns[] = "invalid run data accepted";

void samples() {
    std::uint32_t seed=0x12345678;
    check(math::hash32(seed)==0xf5e71c96u && math::xorShift32(seed)==0x87985aa5u,"effect stream");
    seed=0;
    check(math::xorShift32(seed)==0x510c4619u,"zero seed recovery");
    seed=0x12345678;
    check(math::lcg32(seed)==0x75432777u && seed==0x75432777u,"linear recurrence");
    math::ByteCycle<5> stream({3,6,9,12,15},13);
    std::array<std::uint8_t,8> image{};
    const auto next=[&](int,int){return stream.next();};
    check(!generateIndexed(image.data(),3,2,2,PixelOrder::columns,next) && stream.position()==13,
          "invalid pitch consumed input");
    check(generateIndexed(image.data(),3,2,4,PixelOrder::columns,next) &&
          image==std::array<std::uint8_t,8>{15,6,12,0,3,9,15,0} && stream.position()==4,
          "column-first stream");
    check(generateIndexed(image.data(),3,2,4,PixelOrder::rows,next) &&
          image==std::array<std::uint8_t,8>{3,6,9,0,12,15,3,0} && stream.position()==0,
          "row-first stream");
}

void composition() {
    // Includes an opaque zero and two overlapping vertical runs.
    IndexedRunImage source{3,3,{{0,0,3,0},{1,1,1,3},{2,2,1,4},{0,1,1,5}},{0,1,2,3,4,5}};
    std::array<std::uint8_t,256> ink{};
    std::array<std::uint32_t,256> colors{};
    for (unsigned i=0;i<256;++i) {
        ink[i]=std::uint8_t(i+7);
        colors[i]=0x100u+i;
    }
    const IndexedPiece a{&source,4,-1,true,ink.data(),2,2};
    check(a.bounds().x==-1 && a.bounds().height==6,"mirrored origin");
    std::vector<std::uint32_t> screen(7*5,99);
    std::vector<std::uint8_t> indices(7*5,99);
    a.compose({0,0,4,4},colors,screen,5,7);
    a.blit({0,0,4,4},indices,5,7);
    const int expected[5][7]={
        {99,99,99, 7,99,99,99},
        {99,10,10,12,99,99,99},
        {99,10,10,12,99,99,99},
        {11,99,99, 9,99,99,99},
        {99,99,99,99,99,99,99}
    };
    for (int i=0;i<35;++i) {
        const auto value=expected[i/7][i%7];
        check(indices[i]==value && screen[i]==(value==99?99:colors[value]),"scaled clipped run");
    }
    const auto copy=screen;
    source.runs.push_back({1,1,2,source.indices.size()-1});
    reject([&]{ a.compose({0,0,5,5},colors,screen,5,7); }, acceptedRuns);
    source.runs.back()={1,3,1,0};
    reject([&]{ a.compose({0,0,5,5},colors,screen,5,7); }, acceptedRuns);
    source.runs.pop_back();
    IndexedPiece{&source,8,2}.compose({0,0,5,5},colors,screen,5,7);
    IndexedPiece{}.compose({0,0,5,5},colors,screen,5,7);
    check(copy==screen,"absent, invalid or invisible piece modified output");
}

void retained() {
    IndexedRunImage source{2,2,{{0,0,2,0},{1,1,1,2}},{1,2,3}};
    IndexedRunImage frame{1,1,{{0,0,1,0}},{4}};
    std::array<std::uint32_t,256> palette{0,1,2,3,4,5};
    IndexedLayers layers(1);
    std::array<IndexedPiece,2> base{{{&source,0,0},{&source,2,0,true}}};
    const IndexedPiece cover{&frame,1,1};
    std::vector<std::uint32_t> background(8,9),result=background;
    const auto draw=[&] { return layers.repaint(4,2,palette,background,result); };
    layers.setPieces(std::array<IndexedPiece,0>{},cover);
    check(!draw() && result==background,"occluder escaped the image bounds");
    layers.setPieces(base,cover);
    layers.set(0,{2,0,2,1},0,std::array{1},[](auto& p){p[0]=5;});
    check(draw() && result==std::vector<std::uint32_t>{1,9,5,9,2,4,2,9},"piece and patch order");
    layers.setPieces(base,cover);
    check(!draw(),"unchanged content dirtied the frame");
    auto bad=frame;
    bad.runs[0].length=2;
    const auto candidate=std::array<IndexedPiece,2>{{{&frame,2,1},{&bad}}};
    reject([&]{layers.setPieces(candidate,cover);}, acceptedRuns);
    reject([&]{layers.setPieces(std::array{candidate[0]},IndexedPiece{&bad});}, acceptedRuns);
    reject([&]{layers.setPieces(std::array{candidate[0],IndexedPiece{&frame,0,0,false,nullptr,0}});}, acceptedRuns);
    check(!draw(),"failed replacement dirtied a retained set");
    layers.invalidate({0,0,4,2});
    check(draw() && result==std::vector<std::uint32_t>{1,9,5,9,2,4,2,9},"rejected image retained");
    base[0].x=2;
    layers.setPieces(base,cover);
    check(draw() && result==std::vector<std::uint32_t>{9,9,5,9,9,4,2,3},"old coverage left behind");
    base[1]={};
    layers.hide(0);
    layers.setPieces(base);
    check(draw() && result==std::vector<std::uint32_t>{9,9,1,9,9,9,2,3},"overlap not restored");
    source.indices[1]=0;
    ++base[0].revision;
    layers.setPieces(base);
    check(draw() && result[6]==0,"revision or opaque zero");
    layers.clear();
    check(draw() && result==background && !draw(),"retained clear");

    IndexedLayers overlay(0);
    overlay.setPieces(base);
    check(overlay.publish(4,2,palette)[2]==1,"transparent overlay publication");
    palette[1]=7;
    check(overlay.publish(4,2,palette)[2]==7,"palette invalidation");
    check(overlay.publish(2,2,palette)==std::vector<std::uint32_t>(4),"resize invalidation");
}

void columns() {
    const std::uint8_t glyph[]{1,2,3,99,4,0,6,99};
    std::vector<std::uint8_t> out(12,9);
    check(blitIndexed(glyph,2,3,4,{0,0,2,3},out.data(),3,3,4,{1,-1,2,3},0,
                       {false,false,nullptr,0,true}),"column-major input");
    check(out==std::vector<std::uint8_t>{9,2,9,9,9,3,6,9,9,9,9,9},"column key or pitch");
    check(fillIndexed(out.data(),3,3,4,{-1,0,4,3},7,true),"stipple");
    check(out==std::vector<std::uint8_t>{9,7,9,9,7,3,7,9,9,7,9,9},"clipped stipple phase");
}

void scrolled() {
    const std::uint8_t indices[]{0,1,2,3,4,5};
    std::array<std::uint32_t,256> palette{};
    std::array<std::uint8_t,256> map{};
    for (unsigned i=0;i<6;++i) {
        palette[i]=0x100u*i+255;
        map[i]=5-i;
    }
    const IndexedMaterial page{indices,2,3,palette.data(),map.data(),1};
    std::vector<std::uint32_t> out(9,99);
    for (int first:{0,1,2}) {
        page.writeScrolled(out.data(),3,first);
        for (int y=0;y<3;++y) {
            for (int x=0;x<2;++x) {
                const int i=((y+first)%3)*2+x;
                check(out[3*y+x]==(5-i)*256u+(i==1?0:255),"wrapped page or key");
            }
            check(out[3*y+2]==99,"scroll overwrote padding");
        }
    }
    const auto copy=out;
    reject([&]{page.writeScrolled(out.data(),3,3);}, acceptedRuns);
    reject([&]{page.writeScrolled(out.data(),3,-1);}, acceptedRuns);
    reject([&]{page.writeScrolled(out.data(),1,1);}, acceptedRuns);
    reject([&]{page.writeScrolled(out.data(),SIZE_MAX,1);}, acceptedRuns);
    check(copy==out,"partial scrolling page");
}
void cyclicWindow() {
    const std::array<std::array<std::uint8_t,3>,4> strip{{{1,2,3},{4,5,6},{7,0,9},{10,11,12}}};
    std::vector<std::uint8_t> out(10,99);
    IndexedTransform t;
    t.flipX=t.flipY=t.columnMajor=true;
    const auto window=[&](IndexedRect src) {
        return blitIndexed(strip,src,out.data(),4,2,5,{-1,-1,6,3},0,t);
    };
    check(!window({-1,0,6,3}),"implicit wrapping");
    t.wrapX=true;
    check(!window({-1,1,6,3}) && !window({0,-1,6,3}),"wrapped a row");
    check(out==std::vector<std::uint8_t>(10,99),"rejected window wrote pixels");
    // Both ends cross the seam. After flipping and clipping, columns
    // 3,2,1,0 remain on rows 1,0. A keyed sample and padding stay intact.
    check(window({-1,0,6,3}),"cyclic mirrored window");
    check(out==std::vector<std::uint8_t>{11,99,5,2,99,10,7,4,1,99},"cyclic order and clipping");
    const auto first=out;
    check(window({INT_MAX,0,6,3}) && out==first,"positive origin overflow");
    t={};
    t.wrapX=true;
    const std::uint8_t row[]{1,2,3,4,99};
    const auto scale=[&](int w,int start,int count,int size) {
        return blitIndexed(row,w,1,5,{start,0,count,1},out.data(),4,1,5,{0,0,size,1},-1,t);
    };
    check(!scale(0,0,1,1) && out==first,"wrapped empty image");
    check(scale(4,3,6,3) && out[0]==4 && out[1]==2 && out[2]==4,"cyclic inverse scaling");
    t.columnScale=0.5f;
    check(scale(4,3,6,3) && out[0]==1 && out[1]==3 && out[2]==1,"cyclic forward collisions");
    t.columnScale=0;
    check(scale(4,INT_MIN,4,4) && out[0]==1 && out[3]==4,"negative origin overflow");
    check(blitIndexed(strip,{2,0,4,1},out.data(),4,1,5,{0,0,4,1},-1,t) &&
          out[0]==3 && out[1]==1 && out[2]==2 && out[3]==3,"row array orientation");
}
}

int main() try {
    samples();
    composition();
    retained();
    columns();
    cyclicWindow();
    scrolled();
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
