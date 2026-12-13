#include <vortex/core/graphics/overlay_frame.h>
#include <cstdio>

namespace {
using namespace vortex;
using Pixels=std::vector<std::uint32_t>;
void require(bool ok,const char* why) { if (!ok) throw std::runtime_error(why); }

void modal() {
    OverlayFrame view;
    OverlayRequest pass{{2,1,2,1,2,false},OverlayKey::capturedWorld};
    int draws=0,labels=0,maps=0;
    auto world=[&](Pixels& image){image={unsigned(++draws),7};return true;};
    auto label=[&](Pixels& image) {
        image[1]=0x112233ff;
        image[2]=unsigned(++labels);
        return true;
    };
    auto map=[&](Pixels& image){
        image[2]+=100;
        image[3]=unsigned(++maps);
        return true;
    };
    require(view.draw(pass,world,label,map) && view.ready() && view.image()==Pixels{1,0x112233ff,1,0},
            "live view");
    pass.freeze=true;
    for (unsigned i=1;i<=5;++i)
        require(view.draw(pass,world,label,map) && view.image()==Pixels{1,0x112233ff,101,i} &&
                view.world()==Pixels{1,7} && draws==1 && labels==1,"modal accumulated or redrew base");
    pass.freeze=false;
    require(view.draw(pass,world,label,map) && draws==2 && maps==5 && view.image().back()==0,
            "resume leaked modal marks");
    pass.freeze=true;
    pass.key=OverlayKey::zero;
    const auto gpu=[&](Pixels&){++draws;return true;};
    require(view.draw(pass,gpu,label,map) && draws==3 && view.image()==Pixels{0,0x112233ff,103,6},
            "changed to resident world");
    view.invalidate();
    require(view.draw(pass,gpu,label,map) && draws==4,"world change");
    pass.layout.width=5;
    require(view.draw(pass,gpu,label,map) && draws==5,"layout change");
    require(!view.draw(pass,gpu,label,[](Pixels&){return false;}) && !view.ready(),"modal failure");
    require(view.draw(pass,gpu,label,map) && draws==6,"retry after failure");
    view.canvas(3,3).assign(9,11);
    require(!view.ready() && view.image().back()==11,"full screen replacement");
    require(!view.draw(pass,[](Pixels&){return false;},label,map) && !view.ready(),"world failure");
    require(!view.draw(pass,gpu,[](Pixels& p){p.clear();return true;},map),"incomplete image");
    pass.key.reset();
    require(view.draw(pass,gpu,label,map) && view.image().empty() && draws==8 && maps==9,
            "world-only mode retained a previous overlay");
    pass.freeze=false;
    require(view.draw(pass,gpu,label,map) && view.image().empty(),"disabled overlay");
    pass.key=OverlayKey::capturedWorld;
    require(!view.draw(pass,world,label,map),"short world");
    pass.zoom=-1;
    require(!view.draw(pass,gpu,label,map),"negative capture zoom");
}

void worldOnly() {
    OverlayFrame view;
    auto pass=OverlayRequest::worldOnly(2,1,true);
    int renders=0;
    auto cpu=[&](Pixels& image){image={unsigned(++renders),2};return true;};
    require(view.draw(pass,cpu) && !view.retainedBase() && view.world()==Pixels{1,2},"first frozen world");
    require(view.draw(pass,cpu) && view.retainedBase() && renders==1 && view.image().empty(),"world retention");
    pass.freeze=false;
    require(view.draw(pass,cpu) && !view.retainedBase() && view.world()==Pixels{2,2},"palette invalidation");
    view.invalidate();
    auto resident=[&](Pixels&){++renders;return true;};
    pass.freeze=true;
    require(view.draw(pass,resident) && view.draw(pass,resident) && renders==3,"device retention");
    pass=OverlayRequest::worldOnly(3,2,true);
    require(view.draw(pass,resident) && renders==4,"resized resident target");
    require(!view.draw(OverlayRequest::worldOnly(3,0,true),resident) && !view.ready(),"invalid world");
    require(view.draw(pass,resident) && renders==5,"retry after invalidation");
    // Sparse base after a logical capture shorter than the full HUD.
    view.canvas(2,3).assign(6,0xff);
    require(view.draw({{2,1,2,2,3,false},OverlayKey::capturedWorld},cpu) &&
            view.image()==Pixels{6,2,0,0,0,0},"unpainted rows retained an old canvas");
}

void composition() {
    const OverlayLayout layout{4,1,2,1,2,false};
    const auto extent=layout.output(true,false,1);
    require(extent.width==4 && extent.height==2 && extent.aspect==2 &&
            layout.output(true,true,1).width==2 && !layout.output(false,true).width &&
            layout.output(false).height==1,"target calculation");
    const auto border=OverlayBorder::sample(1,2,[](int){return 1;},[](int,bool right){return right ? 8u : 7u;});
    const Pixels world{1,2,3,4},ink{5,0,9,10};
    OverlayComposer compose;
    const auto* out=compose.compose(layout,world,&ink,OverlayKey::zero,&border);
    require(out && *out==Pixels{5,2,3,4,7,9,10,8},"world, corner, and panel extension");
    const Pixels capture{2,5,9,10};
    out=compose.compose(layout,world,&capture,OverlayKey::capturedWorld,&border);
    require(out && *out==Pixels{1,2,3,5,7,9,10,8},"capture and anchored overlay");
    const auto tint=makeChannelTables([](unsigned,unsigned c){return 255-c;});
    out=compose.compose(layout,world,&ink,OverlayKey::zero,&border,&tint);
    require(out && out->front()==0xffffff05 && out->back()==0xffffff08 && ink.front()==5,"post-composition tint");
    require(compose.compose(layout,world,nullptr)==&world,"disabled overlay copy");
    const OverlayLayout native{2,1,2,1,2,false};
    const Pixels small{2,3};
    require(compose.compose(native,small,&ink,OverlayKey::capturedWorld)==&ink,"native capture alias");
    out=compose.compose(native,small,&ink,OverlayKey::capturedWorld,nullptr,&tint);
    require(out && out!=&ink && out->front()==0xffffff05 && ink.front()==5,"native tint immutable");
    const OverlayBorder empty;
    require(!compose.compose(layout,world,&ink,OverlayKey::zero,&empty) &&
            !compose.compose(layout,world,&small) && !compose.compose(layout,small,nullptr),"incomplete data");
    const OverlayLayout inset{4,2,2,1,1,false,{1,0,1,1,2}};
    const Pixels clear{0,0},scene{12};
    out=compose.compose(inset,scene,&clear,OverlayKey::zero,nullptr,&tint);
    require(out && *out==Pixels{0xffffffff,0xffffff0c,0xffffff0c,0xffffffff,
                                0xffffffff,0xffffff0c,0xffffff0c,0xffffffff},"inset and tint");
}
}

int main() try {
    modal();
    worldOnly();
    composition();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
