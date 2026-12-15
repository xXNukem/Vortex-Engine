#include "test_check.h"

#include <vortex/core/timeline.h>
#include <vortex/core/frame_metrics.h>
#include <vortex/core/graphics/channel_fade.h>
#include <vortex/core/graphics/frame_tween.h>

#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace vortex;
using vortex_test::check;
using vortex_test::reject;
using vortex_test::throws;

void sampling() {
    constexpr std::array<ColorStop,3> ramp{{{-1,{0,20,255}},{1,{255,20,80}},{2,{0,20,0}}}};
    auto middle=sampleGradient(ramp,0);
    check(middle.r==128 && middle.g==20 && middle.b==168 &&
          sampleGradient(ramp,-2).b==255 && sampleGradient(ramp,1).b==80 &&
          sampleGradient(ramp,1.5).b==40 && sampleGradient(ramp,3).b==0,"RGB gradient");
    reject([&]{auto bad=ramp;bad[2].at=0;sampleGradient(bad,0);});
    check(opacity(.5f)==127 && opacity(3,120)==120 && !opacity(-1) &&
          !opacity(std::numeric_limits<float>::quiet_NaN()),"opacity quantization");
    check(smoothStep(-1,0)==0 && smoothStep(0,0)==1 && smoothStep(1,4)==.15625f &&
          smoothStep(5,4)==1,"cubic fade");
    reject([]{smoothStep(1,-1);});
    const std::array<TimeWindow,4> cues{{{0,2},{1,1},{1,0},{2,3}}};
    const auto span=[](TimeWindow cue){return cue;};
    std::vector<std::size_t> order;
    const auto sample=[&](double time,bool stop=false) {
        order.clear();
        return visitActive(cues,time,span,[&](TimeWindow cue,std::size_t i,double elapsed) {
            check(cue.at+elapsed==time,"cue age");
            order.push_back(i);return !stop;
        });
    };
    check(sample(2) && order==std::vector<std::size_t>{3} &&
          sample(1) && order==std::vector<std::size_t>{0,1} &&
          !sample(1.75,true) && order==std::vector<std::size_t>{0} &&
          sample(-1) && order.empty(),"seek overlapping effect windows");
    reject([&]{sample(std::numeric_limits<double>::quiet_NaN());});
    reject([&]{auto bad=cues;bad[0].duration=-1;visitActive(bad,0,span,[](auto...){return true;});});
}

void metrics() {
    ActiveIntervals updates;
    check(!updates.beginFrame(true) && updates.beginFrame(true) && !updates.beginFrame(false),
          "continuous frames");
    updates.beginFrame(true);
    updates.suspend();
    check(!updates.beginFrame(true) && updates.beginFrame(true),"same batch interruption");
    reject([]{ WindowCounter bad(0); });
    WindowCounter counter(.5,1);
    check(!counter.record(0) && !counter.record(.125) && counter.record(.5)==2,"initial window");
    reject([&]{ counter.record(-1); });
    check(!counter.record(.25) && counter.record(.125)==3,"window reload, remainder and event order");
    check(counter.record(1)==1 && counter.record(.5)==2,"elapsed empty windows");
    constexpr std::uint64_t ms=1000000;
    using M=FrameMetrics<2>;
    static std::uint64_t clockNs;
    const auto timer=[] {return clockNs;};
    reject([]{PresentRate invalid(0);});
    reject([]{M invalid(nullptr,1);});
    reject([&]{M invalid(timer,0);});
    PresentRate rate(100*ms);
    rate.recordPresent(0);
    rate.recordPresent(50*ms);
    rate.recordPresent(50*ms);
    rate.recordPresent(4*ms);
    rate.recordPresent(54*ms);
    check(rate.value()==20,"presentation rate from positive intervals");
    rate.recordPresent(80*ms);
    rate.resetInterval();
    rate.recordPresent(10000*ms);
    check(rate.value()==20,"paused rate carried into next sample");
    rate.recordPresent(10200*ms);
    check(rate.value()==5,"presentation rate discarded the pause");

    M metrics(timer,100*ms);
    clockNs=0;
    check(!metrics.finish(),"no open frame");
    metrics.beginFrame();
    {
        M::Scope observe(&metrics,0);
        clockNs=7*ms;
    }
    M::addSample(&metrics,1,3*ms);
    M::addSample(nullptr,12,ms);
    const bool invalid = throws<std::out_of_range>([&] { M::Scope bad(&metrics,2); });
    check(invalid && metrics.frameSamplesNs()[1]==3*ms,"stage samples or bounds");
    clockNs=20*ms;
    check(!metrics.finish() && !metrics.finish(),"single frame below period");
    clockNs=90*ms;
    metrics.beginFrame();
    M::addSample(&metrics,0,5*ms);
    clockNs=100*ms;
    check(metrics.finish() && !metrics.finish(),"single snapshot at period");
    const auto& view=metrics.snapshot();
    check(view.fps==20 && view.ms[0]==6 && view.ms[1]==1.5 && view.totalMs==15 &&
          view.otherMs==7.5,"stage averages and gaps");
    metrics.beginFrame();
    {
        M::Scope disabled(nullptr,8),outer(&metrics,0),inner(&metrics,1);
        clockNs+=100*ms;
    }
    check(metrics.finish() && view.otherMs==0 && view.ms[1]==100,"overlap");
    metrics.beginFrame();
    clockNs+=50*ms;
    check(!metrics.finish(),"partial interval");
    clockNs-=20*ms;
    metrics.beginFrame();
    clockNs+=100*ms;
    check(!metrics.finish() && view.ms[1]==100,"backwards across frames");
    metrics.beginFrame();
    clockNs-=2*ms;
    check(!metrics.finish(),"backwards within frame");
    metrics.reset();
    check(view.fps==0 && view.totalMs==0 && view.ms[1]==0,"reset instrumentation");
}
void motion() {
    check(FrameTween{1,2}.between(-5,0)==-3 && FrameTween{1,2}.between(0,-5)==-2,
          "round signed delta before addition");
    auto r=FrameTween{260,200}.rectangle({81,146,69,74},{100,6,97,105});
    check(r.x==105 && r.y==-36 && r.width==105 && r.height==114,"extrapolated rectangle");
    const auto box=FrameTween{1,2}.expand(3,3,{0,0,6,6});
    check(box.x==2 && box.y==2 && box.width==2 && box.height==2,"round edges separately");
    std::uint32_t from[]{1,2,3,44,4,5,6,55},to[]{0,0,0,22,0,0,0,33};
    FrameTween{1,2}.reveal(from,4,to,4,3,2,1,1,{-1,0,4,3});
    check(to[0]==1 && to[1]==2 && to[2]==3 && to[3]==22 && to[4]==0 && to[5]==0 &&
          to[6]==6 && to[7]==33,"reveal coverage and padding");
    reject([&]{FrameTween{1,2}.reveal(from,2,to,4,3,2,0,1,{0,0,2,2});});
    reject([]{FrameTween invalid(0,0);});
    reject([]{FrameTween{2,1}.rectangle({0,0,5,2},{0,0,1,1});});
    check(FrameTween{1,1}.between(INT_MIN,INT_MAX)==INT_MAX,"large signed delta");
    const bool caught = throws<std::overflow_error>([&] { FrameTween{INT_MIN,1}.between(INT_MAX,INT_MIN); });
    check(caught,"position overflow");
    constexpr TimedFrames strip{5,33,160};
    double time=33.0/160;
    check(strip.sample(time).frame==1 && !strip.advance(time,3*33.0/160) && strip.sample(time).frame==4 &&
          strip.advance(time,1) && strip.sample(time).complete && !strip.advance(time,1),"timed strip");
    reject([&]{strip.advance(time,-1);});
    reject([]{TimedFrames{1,3,0}.sample(0);});
    FixedFrameClock transfer;
    check(transfer.takeBounded(8,100,9,1e-9)==0 && transfer.takeBounded(1-5e-10,100,9,1e-9)==1 &&
          transfer.takeBounded(27-8e-10,100,9,1e-9)==2 && transfer.takeBounded(1,100,9,1e-9)==1 &&
          transfer.takeBounded(1024,100,9,1e-9)==100 && transfer.takeBounded(1,100,9,1e-9)==0,
          "bounded steps and tolerance debt");
    reject([&]{transfer.takeBounded(-1,4,2,0);});
}

void stages() {
    using Gate=StageGate;
    StageSequence<int,std::uint16_t> play{0};
    reject([&]{play.start({},5);});
    reject([&]{play.start({{1,0}},5);});
    reject([&]{play.start({{1,1,Gate::interval}},5);});
    play.start({{1,2},{2,2,Gate::intervalOnPulse,5,true},{3,1,Gate::releaseFirst,8},
                {4,1,Gate::confirm}},5);
    for (bool press:{false,true}) {
        check(play.stage()==1 && !play.frame() && !play.advance(65535,false,true).advanced &&
              play.advance(2).advanced && play.time()==1,"pulse and rollover");
        check(play.advance(5).entered && play.stage()==2 && play.time()==6 &&
              !play.advance(1,false).advanced && play.advance(0).advanced && play.frame()==1 &&
              !play.time(),"counter shared across reveal");
        check(play.advance(100,true,false,true).entered && play.stage()==3 && !play.time() &&
              !play.advance(20,true,true,true).advanced && !play.advance(50,true,true,false).advanced &&
              !play.time(),"one delayed step and release");
        const auto choice=play.advance(press?0:8,true,press,true);
        check(choice.entered && choice.confirmed==press && play.stage()==4 &&
              !play.advance(65535).advanced && play.advance(0,false,true).complete &&
              !play.playing() && play.stage()==5 && !play.advance(1).complete,"terminal acknowledgement");
        play.restart();
    }
    play.reset();
    check(!play.playing() && play.stage()==0,"stage reset");
    play.start({{1,1,Gate::confirm,16,false,10}},2);
    play.awaitPresentation();
    check(play.pending() && !play.advance(99,false,true).complete && !play.time(),"presentation gate");
    play.presented();
    play.presented();
    check(!play.advance(9,false,true).advanced && play.advance(1,false,true).confirmed,
          "minimum reading duration");
    play.awaitPresentation();
    play.restart();
    check(!play.pending() && play.advance(16).complete,"reading timeout");
    reject([&]{play.start({{1,1,Gate::pulse,0,false,2}},2);});
    StageSequence<int> movie{0};
    movie.start({{1,2,Gate::interval,.25}},2);
    reject([&]{movie.advance(-1);});
    reject([&]{movie.start({{2,1,Gate::confirm,NAN}},3);});
    check(!movie.advance(.125).advanced && movie.advance(.125).advanced &&
          movie.advance(.25).complete,"fractional movie");
}

void movies() {
    using Act=FrameAction;
    PulsedFrames<std::uint16_t> play;
    reject([&]{play.start({0,1});});
    reject([&]{play.start({1,0});});
    reject([&]{play.start({1,9,IntervalOrigin::selection,1,0,8});});
    play.start({2,11,IntervalOrigin::selection,2,2,32767});
    for (int i=0;i<2;++i) {
        check(play.pending() && play.advance(4,false)==Act::none &&
              play.advance(2,true)==Act::publish && play.revealing(),"initial pulse");
        check(play.advance(2,true)==Act::reveal && play.advance(1,false)==Act::none &&
              play.advance(2,true)==Act::reveal && !play.revealing(),"reveal samples");
        check(play.advance(0,false)==Act::none && play.pending() && play.frame()==1 &&
              play.advance(12,true)==Act::publish && !play.pending(),"deferred publication");
        check(play.advance(0,true)==Act::publish && !play.frame() && play.pass()==1 &&
              !play.revealing(),"second pass without reveal");
        check(play.advance(32768,true)==Act::none && play.advance(32778,true)==Act::none &&
              play.advance(1,true)==Act::publish && play.advance(11,false)==Act::complete &&
              play.frame()==1 && !play.playing() && play.advance(12,true)==Act::none,"signed rollover");
        play.restart();
    }
    play.start({2,11});
    check(play.advance(100,true)==Act::publish && play.advance(10,true)==Act::none &&
          play.advance(50,false)==Act::none && play.pending() &&
          play.advance(80,true)==Act::publish && play.advance(10,true)==Act::none &&
          play.advance(1,false)==Act::complete,"interval measured from publication");
    play.reset();
    check(!play.pending() && !play.playing() && !play.frame(),"movie reset");
}

void countdowns() {
    Countdown timer(5);
    check(!timer.advance(2) && timer.remaining()==3 && !timer.overrun(),"countdown partial");
    check(timer.advance(3) && timer.expired() && !timer.advance(0),"at zero fires once");
    check(!timer.advance(9) && timer.overrun()==9,"late phase");
    timer.restart(0);
    check(timer.expired() && !timer.advance(1),"inactive countdown");
    timer.restart(10);
    check(timer.advance(30) && timer.overrun()==20 && !timer.remaining(),"overshoot");
    check(!timer.advance(UINT64_MAX) && timer.overrun()==UINT64_MAX,"saturated overshoot");
    Countdown strict(4,Expiry::belowZero);
    check(!strict.advance(4) && !strict.remaining() && !strict.expired() && !strict.advance(0) &&
          strict.advance(1) && strict.overrun()==1 && !strict.advance(1),"strict negative edge");
    strict.restart(0);
    check(!strict.expired() && !strict.overrun() && strict.advance(8) && strict.overrun()==8,"strict reset");
    using Gate=StageGate;
    StageSequence<int,unsigned> stages(0);
    std::vector<int> events;
    auto visit=[&](int stage){events.push_back(stage);};
    stages.start({{1,1,Gate::interval,8},{2,1,Gate::interval,3},{3,1,Gate::interval,5}},0);
    stages.advanceIntervals(5,visit);
    stages.advanceIntervals(3,visit);
    check(events==std::vector<int>{2,3} && stages.time()==3,"delta reused across intervals");
    stages.advanceIntervals(2,visit);
    check(events==std::vector<int>{2,3,0} && !stages.playing(),"terminal entry");
    stages.restart();
    events.clear();
    stages.advanceIntervals(9,[&](int s){visit(s);stages.awaitPresentation();});
    check(stages.stage()==2 && stages.pending() && events==std::vector<int>{2},"entry barrier");
    stages.presented();
    stages.advanceIntervals(6,visit);
    check(!stages.playing() && events==std::vector<int>{2,3,0},"cascade resumes");
    stages.start({{4,2,Gate::interval,2},{5,1,Gate::confirm}},0);
    stages.advanceIntervals(9,visit);
    check(stages.stage()==4 && stages.frame()==1,"stop on a new frame");
    stages.advanceIntervals(9,visit);
    check(stages.stage()==5 && !stages.time(),"stop at input gate");
    FixedFrameClock cap;
    check(cap.takeBounded(INFINITY,4,2,0)==4 && cap.takeBounded(1,4,2,0)==0,"positive overflow cap");
    reject([&]{cap.takeBounded(NAN,4,2,0);});
}

void stepClock() {
    using namespace std::chrono;
    constexpr std::uint64_t second=1000000000;
    StepClock<std::uint8_t,300,1> clock;
    check(clock.ticks(seconds(1))==44,"hardware wrap");
    reject([&]{clock.ticks(nanoseconds(-1));});
    clock.reset(100);
    unsigned total=0;
    auto post=[&](unsigned n){total+=n;return true;};
    const auto select=[&] {return total<60 ? 4u : total<65 ? 1u : 0u;};
    check(!clock.run(100+2*second,second/2,select,post) && total==65 && clock.pending()==85,"policy barrier");
    check(clock.run(100+second/2,second,select,post) && clock.pending()==85,"duplicate timestamp");
    check(!clock.run(100+2*second,second/2,[]{return 5;},[&](int n){post(n);return false;}) &&
          total==70 && clock.pending()==230,"step barrier before later chunks");
    check(clock.run(100+2*second,second/2,[]{return 7;},post) && total==595 && clock.pending()==5,
          "retained host time and incomplete step");
    clock.rebase(0);
    check(clock.run(second/2,second,[]{return 149;},post) && clock.pending()==1,"reset pending count");
    reject([&]{clock.run(second,0,select,post);});
    reject([&]{clock.run(second,second,[]{return -1;},post);});
    StepClock<unsigned,3,2> slow;
    check(slow.ticks(milliseconds(500))==0,"sub-tick sampling");
    check(slow.tickFraction()==.75 && slow.pending()==0,"read-only oscillator phase");
    slow.rebase(second);
    check(slow.run(second+second/2,second,[]{return 1;},post) && total==745,"rebase keeps phase");
    slow.reset();
    check(slow.ticks(milliseconds(500))==0,"reset clears phase");
}

void digits() {
    for (unsigned s:{0u,1u,59u,60u,255u}) for (unsigned f:{0u,1u,200u,255u}) {
        for (auto ticks:{0u,1u,2u,254u,255u,256u,257u,1234u,30000u,500000u}) {
            std::array<std::uint8_t,5> value{{111,2,std::uint8_t(s),std::uint8_t(f),222}};
            auto expected=value;
            for (unsigned n=0;n<ticks;++n) {
                if (expected[3]) --expected[3];
                else if (expected[2]) { --expected[2];expected[3]=255; }
                else if (expected[1]) { --expected[1];expected[2]=59;expected[3]=255; }
                else break;
            }
            countdownDigits(value,1,{60,256},ticks);
            check(value==expected,"digit borrow or saturation");
        }
    }
    std::array<std::uint16_t,3> time{{2,0,0}};
    reject([&]{countdownDigits(time,0,{60,65537},10);});
    reject<std::out_of_range>([&] { countdownDigits(time, 1, {60, 1000}, 1); }, "missing digit");
    countdownDigits(time,0,{60,1000},1);
    check(time[0]==1 && time[1]==59 && time[2]==999,"different digit widths");
    countdownDigits(time,0,{60,1000},UINT64_MAX);
    check(time==decltype(time){},"large countdown");
}

void clocks() {
    FixedFrameClock pulse;
    check(pulse.takePulse(.125,.25)==0 && pulse.takePulse(.5,.375)==.625 &&
          pulse.takePulse(0,.1)==0 && pulse.takePulse(.25,.25)==.25,"variable pulse intervals");
    reject([&]{pulse.takePulse(.1,0);});
    ActiveClock active(true,0);
    check(active.ready(1000,10) && !active.ready(1,10) && active.ready(11,10),"backwards deadline");
    ActiveClock gauges(true,0);
    check(gauges.periods(0,4,true).steps==1 && !gauges.periods(3,4,true).steps &&
          gauges.periods(8,4,true).steps==2 && !gauges.periods(2,4).elapsed &&
          gauges.periods(5,4).steps==1,"absolute periods and rewind");
    gauges.focus(false,8);
    check(!gauges.periods(50,4,true).steps,"inactive periods");
    gauges.focus(true,51);
    const auto sample=gauges.periods(52,4,true);
    check(sample.steps==2 && sample.elapsed==1,"first period on resume");
    check(ActiveClock(true,0).periods(UINT64_MAX,1,true).steps==UINT64_MAX,"period saturation");
    reject([&]{gauges.periods(3,0);});
    PresentationClock regular(4,2,CounterMode::wrap,7,PulseMode::carry,1);
    check(regular.advance(2.375).ticks==1,"wrapped ticks");
    check(regular.advance(.125).ticks==1,"tick carry");
    regular.reset();
    check(regular.advance(.75).pulse && regular.advance(.25).pulse,"pulse carry");
    regular.reset();
    regular.advance(.375);
    regular.resetPulse();
    const auto fresh=regular.advance(.125);
    check(fresh.ticks==1 && !fresh.pulse,"display reset lost oscillator phase");
    PresentationClock delayed(4,2,CounterMode::clamp,3,PulseMode::discard);
    const auto gap=delayed.advance(2.875);
    const auto after=delayed.advance(.125);
    check(gap.ticks==3 && gap.pulse && after.ticks==1 && !after.pulse,"bounded sample");
    reject([&]{ delayed.advance(-1); });
    reject([]{ PresentationClock invalid(4,0); });
    LoopClock marker{2,7,0};
    marker.advanceScaled((7.-5e-10)/40,40);
    check(!marker.reached(1) && marker.reached(1,1e-9),"single-edge tolerance");
    marker.advanceScaled(7./40,40);
    check(marker.reached(1,1e-9),"premature cycle wrap");
    marker.reset();
    marker.advanceScaled(14./40,40);
    check(!marker.reached(1,1e-9),"reset and exact wrap");
    reject([&]{ marker.advanceScaled(1,0); });
    reject([&]{ marker.reached(2); });
}
void tracks() {
    Timeline<char> sequence{3,2,{{0,'a'},{1,'b'},{1,'c'},{5,'d'}}};
    std::string log;
    auto append=[&](char c){log+=c;};
    check(sequence.sample(0,append).frame==0 && log=="a","first cue");
    check(sequence.advance(4,append).frame==2 && log=="abc","burst order");
    check(sequence.sample(2,append).frame==2 && log=="abc","rewound");
    check(!sequence.advance(1,append).complete && log=="abcd","incomplete final frame");
    check(sequence.advance(UINT64_MAX,append).complete && log=="abcd","completion");
    sequence.reset();
    check(sequence.advance(1,append).frame==0 && log=="abcdabc","cue reset");
    reject([]{ Timeline<char> invalid{3,1,{{2,'a'},{1,'b'}}}; });
    reject([]{ Timeline<char> invalid{1,1,{{1,'a'}}}; });
    reject([]{ Timeline<char> invalid{2,UINT64_MAX}; });
    RevealSequence<2> chain;
    log.clear();
    auto step=[&](bool pulse){
        chain.advance(pulse,[](auto){return RevealTrack{2,2};},[&](auto,bool reveal,unsigned frame){
            log+=char((reveal?'a':'0')+frame);
        });
    };
    step(true);step(true);step(false);step(true);step(true);
    check(log=="aba0b0011","reveal, same-sample activation and loops");
    chain.reset();
    log.clear();
    step(true);
    check(log=="a","reveal reset");
}
void fade() {
    FrameRamp longRamp{0,UINT32_MAX,1,true};
    unsigned hits=0;
    auto completed=[&](unsigned){++hits;};
    longRamp.advance(UINT32_MAX,completed);
    check(longRamp.active() && !hits && longRamp.value()==UINT32_MAX,"long ramp endpoint");
    longRamp.advance(1,completed);
    longRamp.to(UINT32_MAX,1,true);
    longRamp.advance(0,completed);
    check(hits==1,"zero interval completion");
    longRamp.advance(1,completed);
    longRamp.to(0,3);
    longRamp.advance(UINT64_MAX,completed);
    check(hits==3 && !longRamp.active() && !longRamp.value(),"long return and static endpoint");
    FrameRamp fade{0,5,2};
    std::vector<unsigned> results;
    const auto onEnd=[&](unsigned value){
        results.push_back(value);
        if (value) fade.to(0,2,true);
    };
    fade.advance(6,onEnd);
    check(fade.value()==0 && fade.active() && results==std::vector<unsigned>{5},"hold endpoint");
    fade.advance(100,onEnd);
    check(!fade.active() && results==std::vector<unsigned>{5,0},"unspent samples");
    fade.to(9,2);
    fade.advance(2,onEnd);
    fade.to(0,1);
    fade.advance(1,onEnd);
    check(fade.value()==3,"ramp reversal");
    check(channelFade<2,63>(0,6,1)==2 && channelFade<2,63>(6,0,1)==4,"first row at steep column");
    check(channelFade<2,63>(2,63,2)==63 && channelFade<2,63>(63,2,2)==2,"exact endpoint");
    reject([]{channelFade<2,63>(0,1,3);});
    reject([]{channelFade<2,63>(64,1,0);});
}
}
int main() try {
    sampling();
    metrics();
    motion();
    stages();
    movies();
    countdowns();
    stepClock();
    digits();
    clocks();
    tracks();
    fade();
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
