#include "vortex/core/graphics/display_layout.h"

#include <climits>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace {
void require(bool ok,int line) {
    if (!ok) {
        std::fprintf(stderr,"Display layout failed at line %d\n",line);
        throw std::runtime_error("Display layout mismatch");
    }
}
#define CHECK(...) require((__VA_ARGS__),__LINE__)

template<class F> void rejects(F operation) {
    try { operation(); }
    catch (const std::invalid_argument&) { return; }
    catch (const std::overflow_error&) { return; }
    throw std::runtime_error("Invalid layout accepted");
}
}

int main() {
    using namespace vortex;
    const DisplayExtent size{33,19};
    CHECK(size.physical(1.5f).width==50 && size.physical(1.5).height==29);
    CHECK(size.physical(0).area()==627 && size.physical(-1).area()==627);
    CHECK(!size.physical(INT_MAX).valid() && !DisplayExtent{INT_MAX,1}.physical(1.f).valid());
    CHECK(!size.physical(std::numeric_limits<float>::infinity()).valid());
    constexpr CanvasProfile plan{320,150,200,4./3,960};
    CHECK(plan.logicalWidth(1)==320 && plan.logicalWidth(4./3)==320 &&
          plan.logicalWidth(16./9)==427 && plan.logicalWidth(21./9)==560 && plan.logicalWidth(16)==960);
    const auto full=plan.project(16./9,3);
    CHECK(!full.nativeMax && full.width==1281 && full.height==450 &&
          full.projectionReferenceWidth==960 && plan.overlay(full).rows()==600);
    const auto native=plan.project(16./9,1,{1920,1080});
    CHECK(native.nativeMax && native.width==1919 && native.height==674 &&
          native.projectionReferenceWidth==1438 && plan.overlay(native).rows()==899);
    const auto wide=plan.project(21./9,1,{1260,540});
    CHECK(wide.width==1259 && wide.height==338 && wide.projectionReferenceWidth==719 &&
          plan.overlay(wide).rows()==451);
    const auto small=plan.project(4./3,1,{123,56});
    CHECK(small.width==320 && small.height==150);
    std::vector<int> modes;
    plan.modes({1920,1080},16./9,6,[&](DisplayExtent mode,bool maximum) {
        modes.push_back(maximum ? -mode.width : mode.width);
        CHECK(mode.height==(maximum ? 1080 : mode.width*5/8));
    });
    CHECK(modes==std::vector<int>({640,960,1280,-1920}));
    rejects([&]{plan.project(1,0);});
    rejects([&]{plan.project(1,INT_MAX);});
    rejects([&]{plan.project(1,1,{15,0});});
    rejects([&]{plan.logicalWidth(std::numeric_limits<double>::quiet_NaN());});
    rejects([&]{plan.modes({1,1},2,INT_MAX,[](auto,bool){});});
    const CanvasProfile square{3,2,3,1,6};
    const auto view=square.project(2,2);
    const auto layout=square.overlay(view);
    std::vector<std::uint32_t> world(12*4),logical(9,77),frame;
    std::iota(world.begin(),world.end(),0u);
    CHECK(captureOverlay(layout,world,logical));
    CHECK(logical==std::vector<std::uint32_t>({15,17,19,39,41,43,77,77,77}));
    auto centered=layout;
    centered.fractionalCenter=true;
    CHECK(captureOverlay(centered,world,logical,5));
    CHECK(logical==std::vector<std::uint32_t>({16,18,20,40,42,44,77,77,77}));
    const auto intact=logical;
    CHECK(!captureOverlay(layout,world,logical,-1) && !captureOverlay(layout,world,world) &&
          !captureOverlay(layout,frame,logical) && logical==intact);
    CHECK(captureOverlay({3,1,3,2,3,false},{1,2,3},logical));
    CHECK(logical==std::vector<std::uint32_t>({1,2,3,40,42,44,77,77,77}));
    CHECK(captureOverlay({5,1,3,2,3,false},{1,2,3,4,5},logical,2));
    CHECK(logical==std::vector<std::uint32_t>({2,3,4,2,3,4,77,77,77}));
    CHECK(captureOverlay({12,4,3,2,3,false},world,logical,3));
    CHECK(logical==std::vector<std::uint32_t>({13,16,19,37,40,43,77,77,77}));
}
