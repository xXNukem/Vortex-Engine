#include "vortex/input/pointer.h"
#include <iostream>
#include <limits>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::input;
void check(bool valid,const char* why) {
    if (!valid) throw std::runtime_error(why);
}
void states() {
    ButtonLatch chord;
    check(chord.update(true) && !chord.update(true),"Duplicate chord press");
    chord.suppress();
    check(!chord.take().held && !chord.update(true),"Suppressed chord rearmed");
    chord.update(false);
    check(chord.update(true),"Released chord did not rearm");
    chord.update(false);
    check(chord.take().pressed && !chord.take().pressed,"Tap did not survive exactly one sample");
    ButtonRepeat action;
    int attempts=0;
    const auto take=[&]() -> std::optional<unsigned> {
        if (++attempts==1) return {};
        return 2;
    };
    constexpr auto press=RepeatMode::press,held=RepeatMode::held;
    check(!action.submit({true,false},held,take) && attempts==0,"inherited hold");
    check(!action.submit({true,true},press,take) && attempts==1 &&
          action.submit({true,false},press,take) && attempts==2 && action.remaining()==2,
          "retry rejected press");
    check(!action.submit({true,true},press,take) && !action.submit({true,false},press,take) &&
          action.submit({true,false},press,take) && attempts==3,"queued press survives waiting");
    action.cancelDelay();
    check(!action.submit({true,false},held,take) && action.submit({false,true},held,take),
          "switch and tap");
    action.suspend();
    check(action.remaining()==2 && !action.submit({false,false},held,take) &&
          !action.submit({true,true},held,take) && action.submit({true,false},held,take),
          "resume with outstanding delay");
    check(!action.submit({false,true},press,take) && !action.submit({},press,take) &&
          !action.submit({true,false},press,take) && attempts==5,"cancel queued tap on release");

    RelativeAxis axis(16);
    axis.add(-17.75);
    check(axis.take()==-1,"Signed axis wrap");
    axis.add(-.25);
    check(axis.take()==-1 && axis.take()==0,"Fractional axis carry");
    axis.add(std::numeric_limits<double>::infinity());
    check(axis.take()==0,"Non-finite motion");
    bool invalid=false;
    try { RelativeAxis bad(0); } catch (const std::invalid_argument&) { invalid=true; }
    check(invalid,"Empty period accepted");
}
void areas() {
    struct Area {
        int left,top,right,bottom;
        PointerTrigger trigger;
        int action;
    };
    const std::vector<Area> regions{
        {0,0,9,7,{{},false},1},
        {9,7,9,7,{1,false},2},
        {5,6,9,7,{{},true},3},
        {0,0,4,6,{1,false},4},
    };
    Pointer pointer{9,7,{0,0,20,20},PointerLimits{1,2,8,6}};
    check(firstRegion(pointer.move(.75f,.5f),regions)==0,"First inclusive hit with fractional carry");
    std::vector<int> actions;
    const auto observe=[&](const Area& area) {
        actions.push_back(area.action);
        if (area.action==1) pointer.drag(true);
    };
    pointer.dispatch(regions,1,false,observe);
    check(actions==std::vector<int>{1,2} && pointer.dragging() && pointer.position()[0]==9,
          "Overlapping press changed position before motion");
    actions.clear();
    pointer.dispatch(regions,2,true,observe);
    check(actions==std::vector<int>{1,3},"Release filters or order");
    check(pointer.move(0,0)==std::array<int,2>{8,6},"Drag bounds");
    pointer.drag(false);
    check(pointer.move(.5f,.5f)==std::array<int,2>{8,6} &&
          pointer.move(.5f,.5f)==std::array<int,2>{9,7},"Fractional motion");
    check(!firstRegion(pointer.move(50,-50),regions),"Miss");
    check(pointer.position()==std::array<int,2>{20,0},"Normal bounds");
    bool invalid=false;
    try { Pointer bad{5,5,{0,0,4,4}}; } catch (const std::invalid_argument&) { invalid=true; }
    check(invalid,"Invalid start accepted");

    const auto row=[](std::size_t i) {return BoxBounds{{0,i*10.},{20,(i+1)*10.}};};
    check(firstRegion({20,10},2,row)==0 &&
          firstRegion({20,10},2,row,BoxBoundary::closed,BoxBoundary::halfOpen)==1 &&
          !firstRegion({20,20},2,row,BoxBoundary::closed,BoxBoundary::halfOpen) &&
          !firstRegion({20,0},0,row),"Mixed boundaries or empty menu");
}
}
int main() try {
    states();
    areas();
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
