#include "test_check.h"

#include <vortex/core/graphics/vector_map.h>
#include <vortex/core/graphics/grid_map.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <vector>

namespace {
using namespace vortex;
using vortex_test::check;
using vortex_test::reject;

constexpr char acceptedMap[] = "invalid map accepted";

// Independent continuous interpolation at each major-axis coordinate.
// Delayed half ties belong to directed strokes. Sorted lines take them early.
void lines() {
    constexpr int width=9,pitch=11;
    std::vector<std::uint8_t> pixels(7*pitch,17);
    PixelCanvas<std::uint8_t> canvas{{-4,-3,width,7},pixels,pitch};
    const auto sub=canvas.window({-3,-2,7,5});
    const auto compareLine = [&](PixelPoint from, PixelPoint to, bool directed) {
        std::fill(pixels.begin(), pixels.end(), 17);
        auto expected = pixels;
        const bool flip = !directed && (from.x > to.x || (from.x == to.x && from.y > to.y));
        const auto start = flip ? to : from;
        const auto end = flip ? from : to;
        const int dx = end.x - start.x;
        const int dy = end.y - start.y;
        const int length=std::max(std::abs(dx),std::abs(dy));
        const auto step=[&](int i,int delta) {
            if (!length) return 0;
            const double n=double(i*std::abs(delta))/length;
            const int d=directed ? int(std::ceil(n-.5)) : int(std::floor(n+.5));
            return delta<0 ? -d : d;
        };
        for (int i=0;i<=length;++i) {
            if (directed ? (i/3)%2!=0 : dx==0 && i==length) continue;
            const int col = start.x + step(i, dx);
            const int row = start.y + step(i, dy);
            if (std::abs(col)<=3 && std::abs(row)<=2) expected[(row+3)*pitch+col+4]=5;
        }
        if (directed) sub.stroke(from, to, 5, 3);
        else sub.line(from.x, from.y, to.x, to.y, 5, VerticalEndpoint::ExcludeBottom);
        check(pixels == expected, "clipped line orientation, tie, padding or dash");
    };

    std::vector<PixelPoint> endpoints;
    for (int x = -6; x <= 6; ++x) {
        for (int y = -5; y <= 5; ++y) endpoints.push_back({x, y});
    }
    for (auto from : endpoints) {
        for (auto to : endpoints) {
            compareLine(from, to, false);
            compareLine(from, to, true);
        }
    }
    sub.stroke({INT_MIN,INT_MIN},{INT_MAX,INT_MAX},88);
    check(pixels[3*pitch+4]==88 && pixels[pitch+2]==88 && pixels[1]==17,"full range seek");
    sub.line(INT_MAX,0,INT_MIN,0,93);
    sub.stroke({0,INT_MAX},{1,INT_MIN},12);
    check(pixels[pitch*3+1]==93 && pixels[pitch*3+4]==12 && pixels[pitch*3+7]==93,"wide endpoints");
    std::vector<std::uint8_t> patch{27};
    IndexedCanvas image({INT_MAX,INT_MAX,1,1},patch);
    reject([&]{image.piece({UINT_MAX,UINT_MAX,{},{}},INT_MIN+1,INT_MIN+1);}, acceptedMap);
    check(patch[0]==27,"unrepresentable piece cannot touch the patch");
    reject([&]{canvas.window({0,1,7,6});}, acceptedMap);
    reject([&]{PixelCanvas<std::uint8_t> invalid({INT_MAX,0,2,1},pixels);}, acceptedMap);
}

void geometry() {
    VectorMap map;
    const IndexedRect box{0,0,41,21};
    check(!map.fit(box,1.),"empty bounds");
    const std::array<Point,4> points{{{0,0},{36,0},{36,16},{0,16}}};
    map.outline(std::array<int,5>{0,1,-1,2,3},0,[&](int i)->std::optional<Point>{
        return i<0?std::nullopt:std::optional{points.at(i)};
    });
    const auto p=map.fit(box,2.5);
    check(p && p->at({0,0}).x==2 && p->at({0,0}).y==18 && p->at({36,16}).x==38 &&
          !map.fit(box,11.),"pixel centres and upright world");
    const auto device=map.fit(box,2.5f,MapFit::continuous);
    unsigned edges=0;
    check(device && device->project({0,0}).x==2.5 &&
          map.visit(*device,[&](Point,Point,std::size_t){++edges;return true;}) && edges==3,
          "continuous projection, missing contour point and closure");
    const auto expanded=map.fit(box,2.5,MapFit::pixelCenters,Point{72,0});
    check(expanded && expanded->at({36,16}).x==20,"single-fit camera bounds");
    std::vector<std::uint32_t> pixels(41*21,0);
    PixelCanvas<std::uint32_t> canvas{box,pixels};
    const std::vector<std::vector<MapStroke<unsigned>>> styles{{{7,0,{1,0}},{5,2}}};
    map.draw(*p,canvas,styles);
    check(pixels[18*41+2]==5 && pixels[18*41+4]==7 && !pixels[10*41+38],"stroke order and dash");
    const SymbolStroke<std::uint32_t> marker[]{{{0,0},{4,0},9}};
    drawMapSymbol(canvas,{20,10},std::acos(-1.)/2,marker);
    check(pixels[10*41+20]==9 && pixels[6*41+20]==9,"oriented map symbol");
    struct Site { char kind; double x,y; };
    const Site sites[]{{'a',18,8},{'a',19,8},{'b',18,8},{'a',35,1}};
    const auto measure=[](char,unsigned){return PixelPoint{2,1};};
    const auto labels=p->labels<char>(sites,{2,1,1,4,36,false},{{20,10,2,2}},measure);
    check(labels.size()==3 && labels[0].count==2 && labels[0].anchorX==21 &&
          labels[0].x==13 && labels[0].y==2,"cluster centre and reserved obstacle");
    check(labels[1].x==20 && labels[1].y==2,"prior label occlusion");
    const auto crowded=p->labels<char>(sites,{2,1,1,4,0,true},{},[](char,unsigned) {
        return PixelPoint{3,3};
    });
    check(crowded.size()==1 && crowded[0].count==3,"overflow combines only like labels");
    labels.front().draw<std::uint32_t>(canvas, 11, 12, 13, 2);
    check(pixels[2*41+13]==12 && pixels[2*41+11]==11 && pixels[10*41+21]==11,"label and leader");
    const auto before=pixels;
    for (auto sample:std::array<PixelPoint,4>{{{INT_MIN,1},{INT_MAX,2},{10,INT_MAX},{2,-1}}})
        reject([&] {
            MapLabel<char>{'X', 10, 10, sample.x, 13, sample.y, 2, 1}.draw<std::uint32_t>(canvas, 50, 51, 52);
        }, acceptedMap);
    check(before==pixels,"invalid bounds must not draw a leader");
    reject([&]{p->labels<char>(sites,{0,1,1,0,4},{},measure);}, acceptedMap);
}

void tiled() {
    constexpr GridMap map{{4,4},{2,2},{1,1},2};
    check(map.origin({INT_MIN,INT_MAX})==MapCell{0,2} &&
          map.origin({1,1},MapCell{0,1},{INT_MAX,INT_MIN})==MapCell{2,0},"pan clamp");
    IndexedLayers layers(4);
    std::array<std::optional<MapCell>,2> pins{};
    unsigned head=0;
    check(addMapMark(pins,head,{2,2}) && !addMapMark(pins,head,{2,2}) &&
          addMapMark(pins,head,{1,2}) && addMapMark(pins,head,{0,0}) && head==1 &&
          pins[1]==MapCell{1,2},"unique marks and rollover");
    std::array<std::uint32_t,256> palette{};
    for (unsigned i=0;i<256;++i) palette[i]=i;
    unsigned reads=0;
    GridMapLayers config{{0,{0,0,6,6}},{1,{0,0,6,6}},{2,{0,0,6,6}},3,0,12};
    const auto frame=[&](MapCell focus,std::optional<MapCell> manual,std::uint64_t revision=0) {
        map.compose(layers,config,{1,1},focus,manual,revision,pins,
            [](auto c){c.border(c.box,1);},
            [&](int x,int y){++reads;return MapTile{std::uint8_t(20+x+4*y),false};},
            [](auto c,auto index,IndexedRect cell){c.dot(cell.x,cell.y,std::uint8_t(70+index));},
            [](auto c,auto project){if (auto p=project({2,2})) c.dot(p->x,p->y,13);});
        return layers.publish(6,6,palette);
    };
    const auto first=frame({2,2},{});
    check(first[0]==1 && first[7]==71 && first[9]==12 && first[19]==25 && reads==4,
          "terrain, points, player and inverted rows");
    config.playerInk.reset();
    check(frame({2,2},{})[9]==13 && reads==4,"blink exposes label without terrain reads");
    config.labels.bounds={};
    pins={};
    check(frame({2,2},{})[9]==30 && reads==4,"removed labels restore terrain");
    check(frame({2,2},MapCell{0,0})[7]==24 && reads==8,"panned map window");
    check(frame({1,1},{},1ull<<48)[7]==24 && reads==12,"high revision changed");
    reject([]{GridMap invalid{{1,1},{2,1},{0,0},2};}, acceptedMap);
}
}
int main() try { lines();geometry();tiled(); }
catch (const std::exception& e){ std::cerr<<e.what()<<'\n';return 1; }
