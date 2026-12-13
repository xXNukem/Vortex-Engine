#include "test_check.h"

#include <vortex/core/graphics/channel_fade.h>
#include <vortex/core/graphics/indexed_overlay.h>
#include <vortex/core/graphics/indexed_text.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {
using namespace vortex;
using vortex_test::check;
using vortex_test::reject;
using vortex_test::throws;

void channels() {
    reject<std::out_of_range>([&] {
        ChannelTransfer::tint(70, {2, 3, 6})(3, 37);
    }, "tint accepted a fourth channel");
    for (unsigned percent=0;percent<=100;++percent) {
        const auto plain=ChannelTransfer::brightness(percent);
        const auto nearest=ChannelTransfer::brightness(percent,ChannelEncoding::nearestSixBits);
        const auto high=ChannelTransfer::brightness(percent,ChannelEncoding::upperSixBits);
        const auto tint=ChannelTransfer::tint(percent,{63,48,0},{1,2,0},87);
        for (unsigned b=0;b<=255;++b) {
            const unsigned v=(b*63+127)/255,upper=(b>>2)*percent/100;
            check(plain(0,b)==b*percent/100 && nearest(1,b)==(v*percent/100*255+31)/63 &&
                  high(2,b)==(percent==100?b:(upper<<2)|(upper>>4)),"quantized fade");
            const auto carry=65536*(100-percent)/100;
            check(tint(0,b)==((v*carry/65536+63*percent/100)*255+31)/63*87/100 &&
                  tint(1,b)==((std::min(v*2,63u)*carry/65536+48*percent/100)*255+31)/63*87/100 &&
                  tint(2,b)==0,"independent tint contributions and final gain");
        }
    }
}

void text() {
    constexpr std::array<std::uint8_t,6> image{1,0,2,2,1,1};
    constexpr GlyphPoint accent[]{{0,-1},{1,-2}};
    const auto decode=[&](std::string_view input,std::size_t offset) {
        const auto c=input[offset];
        if (c==' ') return BitmapGlyph{{2,1,GlyphKind::gap}};
        if (c=='/') return BitmapGlyph{{0,1,GlyphKind::line}};
        if (c=='!') return BitmapGlyph{{0,1,GlyphKind::end}};
        if (c=='_') return BitmapGlyph{{2}};
        BitmapGlyph glyph{{4,c=='+'?2u:1u},{image.data(),3,2}};
        if (c=='*') glyph.marks={accent,2,1,0};
        if (c=='~') glyph.image.inverted=true;
        if (c=='+') {
            glyph.joined={image.data(),3,2,0,3};
            glyph.advance+=3;
        }
        return glyph;
    };
    const GlyphRun run{"  *a ~!x",decode};
    check(run.width()==18 && run.count()==6,"measurement and early termination");
    std::array<std::uint8_t,12*14> pixels{};
    const TextCanvas<std::uint8_t> target{pixels.data(),12,12,14};
    const TextLayout layout{1,2,4,10,10,TextWrap::words};
    check(target.draw(run,layout,{1,3}).fits && pixels[2*14+1]==1 && pixels[2*14+5]==0 &&
          pixels[1*14+2]==1 && pixels[3]==1,"proportional reveal and accent");
    check(target.draw(run,layout,{2,3}).fits && pixels[2*14+5]==1 && pixels[6*14+1]==0,
          "word reflowed during reveal");
    check(target.draw(run,layout).fits && pixels[6*14+1]==1 && pixels[7*14+1]==2,
          "wrapped inverted glyph");
    pixels.fill(9);
    const auto unchanged=pixels;
    check(!target.draw(GlyphRun{"a aaa",decode},layout).fits && pixels==unchanged,
          "oversized word wrote a prefix");
    check(!target.draw(GlyphRun{"a/b/c",decode},layout).fits && pixels==unchanged,
          "overflowing paragraph wrote a prefix");
    const auto joined=GlyphRun{"+z_",decode};
    check(joined.count()==2 && joined.width()==9 && joined.fit(4,1)==.5f,"multi-byte ligature extent");
    check(joined.bytePrefix(1).empty() && joined.bytePrefix(2)=="+z" &&
          joined.bytePrefix(5)=="+z_" && run.bytePrefix(10)=="  *a ~","byte reveal boundaries");
    TextLayout clipping{0,0,2};
    clipping.prefix=1;
    target.draw(joined,clipping);
    check(pixels[3]==1 && pixels[4]==9 && pixels[5]==2 && pixels[12]==9,"joined image and pitch");
    clipping={0,0,3,6,6,TextWrap::afterGlyph};
    const auto result=target.draw(GlyphRun{"abcde",decode},clipping);
    check(!result.fits && result.y==6 && result.x==0,"post-glyph wrap");
    std::array<std::uint32_t,256> palette{};
    palette[1]=0x112233ff;
    palette[2]=0x445566ff;
    std::array<std::uint32_t,36> rgba{};
    TextCanvas<std::uint32_t> colored{rgba.data(),12,3,12,palette.data()};
    colored.markColor=7;
    colored.imageClip=IndexedRect{1,1,5,2};
    colored.draw(GlyphRun{"*a",decode},{0,1,2});
    check(rgba[12]==0 && rgba[14]==palette[2] && rgba[1]==7 && rgba[18]==0,"RGBA clipping");
    const auto words=GlyphRun{"aa/a",decode};
    std::array<float,3> xs{},ys{};
    std::size_t n=0;
    const auto recordPosition = [&](auto, float x, float y) {
        xs.at(n) = x;
        ys.at(n) = y;
        ++n;
        return true;
    };
    check(words.visit(2.5f,3.5f,1.25f,4,recordPosition) && n == xs.size() &&
          xs==std::array<float,3>{2.5f,7.5f,2.5f} && ys[2]==8.5f,"texture coordinates");
    n=0;
    check(words.lines()==2 && words.height(8,5)==13 && words.visit(1,2,2,4,recordPosition,.5f) &&
          n == xs.size() && xs[1]==10 && xs[2]==1 && ys[2]==10,"tracking and line reset");
    n=0;
    check(!words.visit(0,0,1,1,[&](auto,float,float){return ++n<2;}) && n==2,
          "renderer failure continued traversal");
    pixels.fill(0);
    target.draw(GlyphRun{"*",decode},{-2,2,2});
    check(pixels[13]==0 && pixels[0]==1 && pixels[2*14]==2,"negative mark leaked to preceding row");
    const auto columns=[&](std::string_view,std::size_t) {
        return BitmapGlyph{{3},{image.data(),2,3,3,0,0,false,true}};
    };
    colored.imageClip.reset();
    colored.draw(GlyphRun{"cc",columns},{0,0,3});
    check(rgba[0]==palette[1] && rgba[1]==palette[2] && rgba[24]==palette[2] &&
          rgba[25]==palette[1] && rgba[3]==palette[1],"column-major RGBA");
    TextLayout shrink{0,0,3};
    shrink.columnScale=.5f;
    check(target.draw(GlyphRun{"ccc",columns},shrink).x==4,"accumulated advances");
    shrink.roundEach=true;
    check(target.draw(GlyphRun{"ccc",columns},shrink).x==3,"per-glyph advances");
    const bool rejected = throws([&] {
        GlyphRun{"?",[](std::string_view,std::size_t){return GlyphMetrics{1,0};}}.count();
    });
    check(rejected,"decoder failed to advance");
}

void revealLines() {
    const std::array<std::string_view,4> lines{"a","","abc","cc"};
    std::array<std::size_t,4> seen{};
    std::size_t n = 0;
    TextReveal{1,2}.lines(lines,-3,4,[](auto line){return line.size();},
        [&](auto line,int y,std::size_t visible,std::size_t total) {
            check(y==-3+4*int(n) && line.size()==total,"incorrect line offset");
            seen.at(n++) = visible;
        });
    check(n == lines.size() && seen==std::array<std::size_t,4>{1,0,2,0},"ordered multiline reveal");
    const auto max=std::numeric_limits<std::size_t>::max();
    check(TextReveal{1,2}.visible(max)==max/2+1 && !TextReveal{1,0}.visible(max),
          "reveal overflow or zero period");
}

void overlay() {
    std::array<std::uint32_t,256> palette{};
    for (unsigned i=0;i<256;++i) palette[i]=100+i;
    std::uint8_t indices[]{1,2,3,4,5,6};
    IndexedMaterial sprite{indices,3,2,palette.data()};
    std::array<std::uint32_t,60> pixels{};
    const IndexedOverlay target(pixels.data(),8,6,10,IndexedRect{1,1,5,4});
    const std::array<int,2> counts{3,1};
    target.mirrorRows(sprite,0,counts,true);
    check(pixels[10]==0 && pixels[11]==104 && pixels[12]==105 && pixels[13]==106 &&
          pixels[14]==105 && pixels[15]==104 && pixels[16]==0,"mirrored clipping or order");
    target.mirrorRows(sprite,2,counts,true);
    check(pixels[21]==101 && pixels[22]==0 && pixels[25]==101 && pixels[34]==105,
          "reversed row mask");
    target.draw(sprite,0,4,-1,1);
    check(pixels[31]==101 && pixels[32]==102 && pixels[41]==104 && !pixels[51],"pivot and stride");
    target.draw(sprite,1,4,1,0);
    check(pixels[41]==102 && pixels[42]==103 && pixels[43]==106 && !pixels[51],"clipped source offset");
    pixels.fill(0);
    target.prefix(sprite,2,1,3,5);
    check(pixels[12]==101 && pixels[13]==0 && pixels[22]==104,"prefix rounding");
    target.prefix(sprite,2,1,10,5);
    check(pixels[14]==103 && pixels[24]==106,"clamped meter");
    const auto before=pixels;
    target.prefix(sprite,2,1,-1,5);
    target.draw(sprite,std::numeric_limits<int>::min(),1,1,1);
    target.draw({},3,3);
    check(pixels==before,"empty and off-screen images must preserve output");
    std::array<OverlayOffset,3> path{{{0,0},{1,0},{0,2}}};
    OverlayCue cues[]{{0,1,0,0},{1,1,1,3}};
    const auto draw=[&](unsigned tick) {
        pixels.fill(0);
        target.animate(tick,2,path,cues,[&](unsigned index) {
            if (index==4) return IndexedMaterial{};
            return IndexedMaterial{indices+index,1,1,palette.data()};
        });
        return pixels;
    };
    const auto crossed=draw(2);
    check(!draw(0)[11] && crossed[11]==104 && draw(3)==crossed && draw(4)==decltype(pixels){} &&
          draw(6)[31]==106 && draw(8)==decltype(pixels){} && draw(2)==crossed,
          "delayed, overlapping, missing, expired and replayed animation");
    const bool rejected = throws([&] { target.mirrorRows(sprite,1,std::array<int,2>{2,4}); });
    check(rejected && pixels==crossed,"invalid row handled after partial write");
    std::array<std::uint8_t,256> mapping{};
    mapping[1]=7;
    mapping[2]=8;
    check(mapIndexed(indices,2,2,3,{-1,-1,3,2},mapping.data()) && indices[0]==7 && indices[1]==8 &&
          indices[2]==3 && indices[3]==4,"clipped remap");
}

void centeredLines() {
    const auto width=[](std::string_view s){return float(s.size());};
    constexpr std::string_view lines[]{"A B","C","longer","xy","z"};
    int n=0;
    const auto emit=[&](std::string_view s,float x,float y) {
        check(n<5 && s==lines[n] && x==5-width(s)*.5f && y==n*3+1,"wrapped line");
        ++n;
        return true;
    };
    check(wrapCentered("A B C longer xy z",3,5,1,3,width,emit) && n==5,"wrap and oversize");
    n=0;
    check(wrapCentered("",3,5,1,3,width,emit) && !n &&
          !wrapCentered("A",0,5,1,3,width,emit) &&
          !wrapCentered("A",3,5,1,3,[](auto){return -1.f;},emit) && !n,"invalid text metrics");
    check(!wrapCentered("  a b",1,5,1,3,width,[&](std::string_view s,float,float) {
        ++n;
        return s==" ";
    }) && n==2,"leading spaces and cancellation");
}

void digits() {
    std::array<unsigned,3> field{},visit{};
    unsigned n=0;
    const auto digit=[&](unsigned i,unsigned d){field.at(i)=d;visit.at(n++)=i;};
    visitDigits(7,3,digit);
    check(field==std::array<unsigned,3>{0,0,7} && visit==std::array<unsigned,3>{0,1,2},
          "zero padding");
    n=0;
    visitDigits(9071,3,digit,DigitOrder::rightFirst);
    check(field==std::array<unsigned,3>{0,7,1} && visit==std::array<unsigned,3>{2,1,0},
          "right-to-left and truncation");
    n=0;
    visitDigits(0,0,digit);
    visitDigits(1,28,[&](unsigned i,unsigned d){check(d==unsigned(i==27),"wide digits");++n;});
    check(n==28,"requested field width");
}
}

int main() {
    try {
        channels();
        text();
        revealLines();
        overlay();
        digits();
        centeredLines();
    }
    catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
