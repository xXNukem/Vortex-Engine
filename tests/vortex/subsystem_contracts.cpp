#include "vortex/core/geometry/box_contact.h"
#include "vortex/core/geometry/polygon.h"
#include "vortex/core/graphics/frame_operations.h"
#include "vortex/core/graphics/indexed_blit.h"
#include "vortex/core/graphics/indexed_material.h"
#include "vortex/core/math/tabulated_angle.h"
#include "vortex/core/rational_time.h"
#include "vortex/effects/surface_query.h"
#include "vortex/render/first_person/sprites/billboard_query.h"
#include "vortex/render/first_person/vertical_spans.h"
#include "vortex/world/navigation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace vortex;

#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr << '\n'; return false; } } while (false)

bool fixedGeometry() {
    static_assert(math::fixedFloor<65536>(-65537)==-2 && math::fixedFloor<65536>(-65536)==-1);
    static_assert(math::fixedFloor<65536>(INT64_MIN)==-140737488355328LL);
    Point corner{0,0};
    CHECK(resolveBoxEntry({-1,-1},corner,{0,0},{2,2},BoxBoundary::closed,1)==BoxFace::minY);
    CHECK(corner.x==0 && corner.y==-1);
    Point upper{2,1};
    CHECK(!resolveBoxEntry({3,1},upper,{0,0},{2,2},BoxBoundary::halfOpen));
    const auto connected=navigation::reachable(4,1,[](std::size_t node,auto visit) {
        visit(node);
        if (node==1) { visit(3); visit(99); }
    });
    CHECK(connected==std::vector<bool>({false,true,false,true}));
    const auto rotated=math::rotateFixed<4>(-3,2,2,1);
    CHECK(rotated[0]==-2 && rotated[1]==0);
    const auto reflected=math::rotateFixed<4>(2,-3,2,1);
    CHECK(reflected[0]==1 && reflected[1]==-1);
    return true;
}

bool rotateLines() {
    std::array<unsigned char,7> indexLine{1,9,2,9,3,9,4};
    std::array<unsigned,7> colorLine{10,7,20,7,30,7,40};
    const auto originalIndices=indexLine;
    const auto originalColors=colorLine;
    rotateTexelLine(4,2,indexLine.data(),colorLine.data());
    CHECK((indexLine==std::array<unsigned char,7>{2,9,3,9,4,9,1}));
    CHECK((colorLine==std::array<unsigned,7>{20,7,30,7,40,7,10}));
    rotateTexelLine(4,-2,indexLine.data()+6,colorLine.data()+6);
    rotateTexelLine(1,1,indexLine.data());
    rotateTexelLine(0,1,static_cast<unsigned*>(nullptr));
    CHECK(indexLine==originalIndices && colorLine==originalColors);
    return true;
}

bool sampleIntervals() {
    std::uint8_t samples=29;
    CHECK(!consumeSampleInterval(samples,30) && samples==29);
    samples+=2;
    CHECK(consumeSampleInterval(samples,30) && !samples);
    SampleInterval interval;
    CHECK(!interval.advance(24,25) && interval.advance(1,25));
    CHECK(interval.advance(UINT64_MAX,25) && !interval.advance(0,25));
    for(auto divisor:{1u,7457u,4294967295u}) {
        std::uint64_t phase = 0, partition = 0;
        const auto whole=elapsedTicks(9999999999999,1193182,divisor,phase);
        auto ticks=elapsedTicks(3456789012,1193182,divisor,partition);
        ticks+=elapsedTicks(9999999999999-3456789012,1193182,divisor,partition);
        CHECK(whole==ticks && phase==partition);
    }
    std::uint64_t phase = 42;
    try { elapsedTicks(UINT64_MAX,UINT32_MAX,1,phase); return false; }
    catch(const std::overflow_error&) { CHECK(phase==42); }
    return true;
}

bool indexedBlits() {
    sprites::Bank bank,copy=bank;
    CHECK(bank.version.value!=copy.version.value);
    const auto old=bank.version.value;
    bank.version.invalidate(); CHECK(bank.version.value!=old);
    const std::uint8_t indexed[]={9,1,0,9,9,2,3,9};
    std::uint8_t canvas[10];
    std::fill_n(canvas,10,7);
    CHECK(blitIndexed(indexed,3,2,4,{1,0,2,2},canvas,4,2,5,{-1,0,4,2},0));
    CHECK(canvas[0]==1 && canvas[1]==7 && canvas[5]==2 && canvas[6]==3 && canvas[4]==7);
    CHECK(blitIndexed(indexed,3,2,4,{1,0,2,2},canvas,4,2,5,{1,0,2,2}));
    CHECK(canvas[1]==1 && canvas[2]==0 && canvas[7]==3 && canvas[9]==7);
    CHECK(!blitIndexed(indexed,3,2,4,{2,0,2,2},canvas,4,2,5,{1,0,2,2}));
    // Independent source walk from the cinematic scaler, including clipped phase.
    std::uint8_t picture[35];
    for(int i=0;i<35;++i) picture[i]=i%7;
    for(int w:{1,3,6,13}) for(int h:{1,4,9}) for(int left:{-5,0,3}) {
        std::uint8_t actual[72],expected[72];
        std::fill_n(actual,72,81); std::fill_n(expected,72,81);
        for(int y=0;y<8 && y+2<h;++y) for(int x=std::max(0,left);x<8 && x<left+w;++x) {
            const int sx=((x-left)*((7<<16)/w))>>16,sy=((y+2)*((5<<16)/h))>>16;
            if(auto pixel=picture[sy*7+sx]) expected[y*9+x]=pixel;
        }
        CHECK(blitIndexed(picture,7,5,7,{0,0,7,5},actual,8,8,9,{left,-2,w,h},0));
        CHECK(std::equal(actual,actual+72,expected));
    }
    // Forward coverage: columns 0,1 and 2,3 collide; a later key leaves prior ink.
    const std::uint8_t ink[]={1,0,2,3,4,0,99};
    std::uint8_t inkMap[256]{},label[5]={8,8,8,8,8};
    inkMap[1]=11; inkMap[2]=12; inkMap[3]=13; inkMap[4]=14;
    CHECK(blitIndexed(ink,6,1,7,{0,0,6,1},label,4,1,5,{0,0,6,1},0,{false,false,inkMap,.5f}));
    CHECK(label[0]==11 && label[1]==13 && label[2]==14 && label[3]==8 && label[4]==8);
    std::uint32_t colors[256]{},rgba[4]={8,8,8,8};
    for(unsigned i=0;i<256;++i) colors[i]=i;
    IndexedMaterial forward{ink,6,1,colors,inkMap,0};
    CHECK(composeIndexed(forward,7,{0,0,6,1},rgba,3,1,4,{-1,0,6,1},
                         IndexedSampling::Ratio,true,false,.6f));
    CHECK(rgba[0]==12 && rgba[1]==8 && rgba[2]==11 && rgba[3]==8);
    return true;
}

// Walk in row-major order so a later pixel can observe an earlier write
// when the source and destination subviews alias each other.
bool restoreCase(int sourceOffset, int targetOffset, int left, int top, int right, int bottom) {
    std::array<std::uint32_t, 64> actual{};
    for (unsigned i = 0; i < actual.size(); ++i) actual[i] = 0x12340000u + i * 257;
    auto expected = actual;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 5; ++x) {
            if (x < left || x >= right || y < top || y >= bottom)
                expected[targetOffset + y * 8 + x] = expected[sourceOffset + y * 7 + x];
        }
    }
    restoreOutsideRect(actual.data() + sourceOffset, 7, actual.data() + targetOffset, 8,
                       5, 4, left, top, right, bottom);
    return actual == expected;
}

bool overlappingCopies() {
    for (int sourceOffset : {0, 1, 7}) for (int targetOffset : {0, 1, 7}) {
        for (int left : {-2, 0, 2, 7}) for (int right : {-1, 2, 5, 8}) {
            for (int top : {-1, 1, 4}) for (int bottom : {0, 2, 6}) {
                CHECK(restoreCase(sourceOffset, targetOffset, left, top, right, bottom));
            }
        }
        std::array<std::uint32_t,48> actual{},expected{};
        for(unsigned i=0;i<actual.size();++i) actual[i]=0xaabb0000+i;
        expected=actual;
        for(int y=0;y<4;++y) for(int x=0;x<5;++x)
            expected[targetOffset+y*7+x]=expected[sourceOffset+y*7+x];
        blitNearest(actual.data()+sourceOffset,5,4,7,actual.data()+targetOffset,7,5,4,0,0,1,1);
        CHECK(actual==expected);
    }
    return true;
}

bool pixelSampling() {
    std::uint32_t padded[24];
    for(unsigned i=0;i<24;++i) padded[i]=0x12340000+i;
    for(int crop=-1;crop<5;++crop) {
        std::uint32_t result[12]{};
        blitNearest(padded,6,3,8,result,4,3,3,crop,0,1,1);
        for(int y=0;y<3;++y) for(int x=0;x<3;++x)
            CHECK(result[y*4+x]==padded[y*8+std::clamp(crop+x,0,5)]);
        CHECK(!result[3] && !result[7] && !result[11]);
    }
    for(double scale:{1.,1.5,3.,4.25}) {
        const PixelAxis axis{scale,17};
        for (int quarters = -5; quarters < 18 * 4; quarters += 2) {
            const double x = quarters * 0.25;
            CHECK(axis.edge(x)==std::clamp(int(std::lround(x*scale)),0,17));
            CHECK(axis.sample(x)==std::clamp(int((x+.5)*scale),0,16));
        }
    }
    ChannelTables lut{};
    lut[0][1]=0x55000000;
    std::uint32_t color=0x010000ab;
    applyChannelTables(&color,&color,1,lut); CHECK(color==0x550000ab);
    std::uint32_t src[]={0,1,2,3,4,5},dst[2]{};
    blitNearest(src,6,1,6,dst,2,2,1,0,0,3,1); CHECK(dst[0]==1 && dst[1]==4);
    std::uint32_t palette[256]{}; palette[1]=0xffffffff;
    std::uint8_t indices[]={0,1},translation[256]{};translation[0]=1;
    IndexedMaterial material{indices,2,1,palette,translation,0};
    CHECK(material.repeated(-2,0)==0xffffff00);
    material.keyAfterTranslation=true;CHECK(material.repeated(-2,0)==0xffffffff);
    std::uint32_t output[]={17,17,17,17,17};
    CHECK(composeIndexed(material,2,{0,0,2,1},output,4,1,5,{-1,0,4,1}));
    CHECK(output[0]==0xffffffff && output[1]==17 && output[2]==17 && output[4]==17);
    std::uint8_t flipped[]={8,8};
    CHECK(blitIndexed(indices,2,1,2,{0,0,2,1},flipped,2,1,2,{0,0,2,1},0,{true,true,translation}));
    CHECK(flipped[0]==0 && flipped[1]==8);
    applyChannelTables(&color,&color,1,lut,true); CHECK((color&255)==255);
    return true;
}

bool verticalSpans() {
    std::vector<first_person::SampleRun> runs;
    first_person::sampleRuns(runs,1,{2,2,2,3},[](int row){return row==3;});
    CHECK(runs.size()==3 && runs[0].end==3 && runs[2].source==3);
    std::vector<first_person::VerticalSpan> spans;
    first_person::appendMaskedSpan(spans,{0,8,0,1,1,2,0},1,7,[](std::int64_t n){return n!=2;});
    CHECK(spans.size()==2 && spans[0].end==3 && spans[1].begin==5 && spans[1].origin==0);
    return true;
}

bool surfaceContacts() {
    Point vertices[]={{0,0},{4,0},{4,4},{2,2},{0,4}};
    auto vertex=[&](std::size_t i){return vertices[i];};
    CHECK(polygonContains({2,2},5,vertex,1e-8) && !polygonContains({2,3},5,vertex,1e-8));
    CHECK(!polygonContains({0,0},1,vertex,1e-8) && polygonBounds(5,vertex).area2==24);
    auto hit=effects::verticalContact({0,0,1},{4,0,1},{2,-1},{2,1},1,2,false);
    CHECK(hit && hit->time==.5 && hit->normal.x==-1);
    sprites::Image image;image.texture.width=4;image.texture.height=2;image.anchorX=1;
    sprites::Instance obj{2,0,0,2,0,true};
    auto impact=sprites::intersectBillboard(obj,image,{0,0},{1,0},{1,0},0,3);
    CHECK(impact && impact->u==3 && impact->distance==2);
    CHECK(!sprites::intersectBillboard(obj,image,{0,0},{1,0},{1,0},0,2));
    auto scaledHit=sprites::intersectBillboard(obj,image,{0,0},{2,0},{1,0},0,1.5);
    CHECK(scaledHit && scaledHit->distance==1 && scaledHit->u==3);
    return true;
}

bool routePriority() {
    std::vector<bool> visited(3);
    auto links=[](std::size_t node,auto visit) {
        if(node==0) {visit(0,1,0,20);visit(1,1,1,4);visit(2,1,1,4);}
        if(node==1) {visit(0,0,0,0);visit(1,2,4,4);}
    };
    const auto choice = navigation::firstLink(0, 2, 0, visited, links,
                                             [](int a, int b) { return std::abs(a - b); });
    CHECK(choice.link == 1 && choice.cost == 1 && !visited[0] && !visited[1]);
    try {
        navigation::firstLink(0,2,0,visited,links,[](int,int)->double { throw 7; });
        return false;
    } catch(int value) { CHECK(value==7 && !visited[0] && !visited[1]); }
    return true;
}
}

int main() {
    const bool ok = fixedGeometry() && rotateLines() && sampleIntervals() && indexedBlits() &&
                    overlappingCopies() && pixelSampling() && verticalSpans() &&
                    surfaceContacts() && routePriority();
    return ok ? 0 : 1;
}
