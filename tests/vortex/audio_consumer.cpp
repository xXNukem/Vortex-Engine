#include "vortex/audio/channel_pair.h"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace vortex::audio;

void check(bool value,const char* message) {
    if (!value) throw std::runtime_error(message);
}

void admission() {
    Mixer mixer({2,2});
    const std::vector<Sample> samples{
        {{1,1},1,std::nullopt},{{.5f,.5f},1,Loop{0,2,2}},{{},1,std::nullopt}};
    mixer.setSamples(samples);
    check(!mixer.trigger(99,Trigger::sustain) && !mixer.trigger(2,Trigger::oncePerActivation),
          "Invalid cue started");
    check(mixer.play(0) && mixer.play(0) && !mixer.trigger(1,Trigger::oncePerActivation),
          "Raw overlap or exhausted voice policy changed");
    std::array<float,4> out{};
    mixer.render(out.data(),2);
    check(mixer.trigger(1,Trigger::oncePerActivation) && mixer.statistics(1)->requests==2,
          "Failed admission was latched");
    mixer.stopAll();
    mixer.render(out.data(),2);
    check(mixer.trigger(0,Trigger::oncePerActivation),"Episode did not start");
    mixer.render(out.data(),2);
    check(!mixer.trigger(0,Trigger::oncePerActivation) && mixer.statistics(0)->requests==3,
          "Held level repeated after natural completion");
    mixer.trigger(0,Trigger::oncePerActivation,false);
    check(mixer.trigger(0,Trigger::oncePerActivation),"New episode failed");
    mixer.trigger(0,Trigger::oncePerActivation,false);
    check(!mixer.trigger(0,Trigger::ifIdle) && mixer.trigger(1,Trigger::sustain),
          "Tail overlapped or unrelated sustain was suppressed");
    mixer.render(out.data(),4);
    check(mixer.statistics(0)->completed==4 && !mixer.trigger(1,Trigger::sustain) &&
          mixer.statistics(1)->wraps==2 && mixer.trigger(0,Trigger::ifIdle),"Sustain or pulse changed");
    mixer.trigger(1,Trigger::sustain,false);
    check(!mixer.trigger(1,Trigger::sustain),"Release tail was doubled");
    mixer.render(out.data(),2);
    check(mixer.active()==0 && mixer.statistics(1)->stopped==2 && mixer.trigger(1,Trigger::sustain),
          "Did not retry after release");
    mixer.render(out.data(),2);
    mixer.stopAll();
    mixer.render(out.data(),2);
    check(out[0]==.125f && out[1]==0 && !mixer.active(),"Global release bypassed envelope");
    mixer.setSamples(samples);
    check(mixer.trigger(0,Trigger::oncePerActivation) && mixer.statistics(0)->started==1,
          "Reload retained counters or latches");
}

void batches() {
    ChannelPair pair({1,0});
    const std::vector<Sample> samples{
        {{.75f,.75f,.75f},1,std::nullopt},{{.5f,.25f,-1},1,Loop{0,3,3}},{{},1,std::nullopt}};
    pair.setSamples(samples);
    std::array<float,1025> out{};
    check(pair.cues(std::vector<ChannelCue>{{0,0},{1,1}}),"Pair failed to start");
    pair.render(out.data(),1);
    check(out[0]==1 && pair.cues(std::vector<ChannelCue>{{0,std::nullopt}}),"Pair clipping failed");
    pair.render(out.data(),out.size());
    for (std::size_t i=0;i<out.size();++i)
        check(out[i]==samples[1].pcm[(i+1)%3],"Replacement moved the other cursor");
    check(!pair.cues(std::vector<ChannelCue>{{1,2},{3,0},{0,0}}) && !pair.active(1) && pair.active(0),
          "Invalid entry affected unrelated commands");
    pair.setSamples({});
    check(!pair.active(0) && !pair.replace(1,0),"Empty bank retained a channel");
    ChannelMixer<1> mono({1,0});
    mono.setSamples(samples);
    const auto decode=[](int id) {
        PlayOptions options;
        options.gain=.5f;
        return ChannelCue{0,id<0 ? std::nullopt : std::optional<std::size_t>(id),options};
    };
    check(mono.cues(std::array<int,3>{1,-1,0},decode),"Translated batch rejected");
    mono.render(out.data(),4);
    check(out[0]==.375f && out[2]==.375f && out[3]==0 && !mono.active(0),"Mono replacement order changed");
}

void composition() {
    MonoTrack track(4,1.25);
    track.mix(0,1.25,[](double){return .5f;});
    unsigned calls=0;
    track.mix(.49,.75,[&](double t){
        check(t==double(calls++)/4,"Wrong local time");
        return 1.5f;
    });
    track.mix(.5,.25,[](double){return -1.5f;});
    track.mix(1.,2.,[&](double){++calls;return -3.f;});
    track.mix(2.,2.,[&](double){++calls;return 0.f;});
    check(calls==4 && track.finish(.75f)==std::vector<float>{.5f,.75f,.5f,.75f,-.75f} &&
          track.finish().empty(),"Track order, extent or final clipping changed");
    try { track.mix(-.1,1,[](double){return 0.f;}); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Negative offset accepted");
}
}

int main()
{
    admission();
    batches();
    composition();
    float output[]={.75f,-.5f,.5f};
    const float contribution[]={.75f,-.75f,-.25f};
    vortex::audio::addSaturated(output,contribution,3);
    if(output[0]!=1.f || output[1]!=-1.f || output[2]!=.25f) return 1;

    using namespace vortex::audio;
    std::vector<float> shaped;
    prepareOneShot({1,-1,.5f,-.5f},shaped,.5f,4);
    if (shaped!=std::vector<float>{.125f,-.25f,.125f,-.0625f}) return 8;
    prepareOneShot({1},shaped,.5f,0);
    if (shaped!=std::vector<float>{.5f}) return 9;
    const auto normalized=pcm16ToFloat(std::array<std::int16_t,3>{-32768,0,16384});
    if (normalized!=std::array<float,3>{-1,0,.5f}) return 10;
    Mixer mixer({2, 0, 0.5f});
    mixer.setSamples({
        {{1.0f, 0.5f, -1.0f}, 0.5f, std::nullopt},
        {{0.0f, 0.5f, 1.0f}, 1.0f, Loop{1, 3, 2}}
    });
    if (!mixer.play(0) || !mixer.play(1) || mixer.play(0)) return 1;

    std::array<float, 6> pcm{};
    mixer.render(pcm.data(), pcm.size());
    const std::array<float, 6> expected{0.125f, 0.1875f, 0.0f, 0.25f, 0.125f, 0.25f};
    if (pcm != expected || mixer.active() != 1 || mixer.playing(0)) return 2;

    const auto first = mixer.statistics(0);
    const auto second = mixer.statistics(1);
    if (!first || first->requests != 2 || first->started != 1 ||
        first->completed != 1 || first->sourceFrames != 3 ||
        !second || second->wraps != 3 || second->sourceFrames != pcm.size()) return 3;

    for (float frame : pcm) std::cout << frame << ' ';
    std::cout << '\n';

    mixer.stop(1);
    mixer.render(pcm.data(), 1);
    if (pcm.front() != 0 || mixer.active() != 0 || mixer.statistics(1)->stopped != 1) return 4;

    Mixer faded({1, 5});
    faded.setSamples({{{1.0f}, 1.0f, Loop{0, 1, 1}}});
    if (!faded.play(0)) return 5;
    faded.render(pcm.data(), 5);
    if (pcm[4] != 1.0f) return 6;
    faded.stop(0);
    faded.render(pcm.data(), 5);
    if (pcm[4] != 0 || faded.active() || faded.statistics(0)->stopped != 1) return 7;
}
