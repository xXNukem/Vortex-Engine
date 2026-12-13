#pragma once
#include "frame_sequence.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace vortex {
// Independent tick and display clocks. Elapsed time is in seconds. Long
// intervals produce one display pulse, never a burst of renders. Carry retains
// sub-frame phase up to a configurable stall cap (zero means no cap). Discard
// restarts the pulse at the sample. Wrap reduces elapsed time before conversion
// and rolls over at limit+1. Clamp preserves the fraction but drops excess ticks.
enum class CounterMode { count, wrap, clamp };
enum class PulseMode { carry, discard };
struct PresentationSample { std::uint64_t ticks; bool pulse; };
class PresentationClock {
public:
    PresentationClock(double ticksPerSecond,double displayHz,
                      CounterMode counter=CounterMode::count,unsigned limit=0,
                      PulseMode pulse=PulseMode::carry,double displayCapSeconds=0)
        : rate_(ticksPerSecond),frequency_(displayHz),cap_(displayCapSeconds),
          counter_(counter),limit_(limit),mode_(pulse) {
        if (!(rate_>0) || !std::isfinite(rate_) || !(frequency_>0) || !std::isfinite(frequency_) ||
            !(cap_>=0) || !std::isfinite(cap_) || (counter!=CounterMode::count && !limit_))
            throw std::invalid_argument("Invalid presentation clock");
    }
    // A cut may rearm only the display pulse while the oscillator continues.
    void resetPulse() { display_={}; }
    void reset() { ticks_={};resetPulse(); }
    PresentationSample advance(double seconds) {
        if (!(seconds>=0) || !std::isfinite(seconds))
            throw std::invalid_argument("Invalid elapsed seconds");
        const auto period=std::uint64_t(limit_)+1;
        const double elapsed=counter_==CounterMode::wrap ? std::fmod(seconds,double(period)/rate_) : seconds;
        const double frames = (cap_ != 0 ? std::min(cap_, seconds) : seconds) * frequency_;
        auto ticks=ticks_;
        std::uint64_t count=counter_==CounterMode::clamp ? ticks.takeBounded(elapsed*rate_,limit_)
                                                        : ticks.take(elapsed*rate_,1);
        if (counter_==CounterMode::wrap) count%=period;
        const bool pulse=mode_==PulseMode::carry ? display_.take(frames,1)!=0 : display_.pulse(frames);
        ticks_=ticks;
        return {count,pulse};
    }
private:
    double rate_,frequency_,cap_;
    CounterMode counter_;
    unsigned limit_;
    PulseMode mode_;
    FixedFrameClock ticks_,display_;
};

// Stateless cues for a frame at an absolute time, including overlapping
// intervals and backwards seeks. window(event) returns a start and duration
// in seconds. A zero duration is empty. Ordered visits borrow each active
// event, its index and elapsed time, for the call only. False stops early.
// Invalid inputs throw when reached. See timeline.cpp.
struct TimeWindow { double at,duration; };
template<class Events,class Window,class Visit>
bool visitActive(const Events& events,double seconds,Window window,Visit visit) {
    if (!std::isfinite(seconds)) throw std::invalid_argument("Invalid cue sample");
    std::size_t index=0;
    for (const auto& event:events) {
        const TimeWindow span=window(event);
        if (!std::isfinite(span.at) || !std::isfinite(span.duration) || span.duration<0)
            throw std::invalid_argument("Invalid cue window");
        const auto elapsed=seconds-span.at;
        if (elapsed>=0 && elapsed<span.duration && !visit(event,index,elapsed)) return false;
        ++index;
    }
    return true;
}

// Cubic fade shared by visual cues and PCM envelopes. Elapsed and duration
// use the same units. Clamp outside the interval and sample a zero-duration
// transition as a hard cut at zero.
constexpr float smoothStep(double elapsed,double duration) {
    if (!(duration>=0)) throw std::invalid_argument("Invalid fade duration");
    if (elapsed<0) return 0;
    if (elapsed>=duration) return 1;
    const auto t=elapsed/duration;
    return float(t*t*(3.-2.*t));
}

// Event times start at zero. Supply a sorted schedule (equal times dispatch
// in insertion order) and a positive frame length in native ticks. An advance
// emits every crossed cue once, even on late samples. The last frame occupies
// its full interval. reset rearms all cues. A backwards sample never rewinds.
// A callback receives a borrowed value synchronously and may not reenter.
// Exceptions leave the failing cue consumed. All mutation is single-threaded.
template<class Event>
class Timeline {
public:
    struct Cue { std::uint64_t tick; Event value; };
    Timeline(unsigned frames,std::uint64_t frameTicks,std::vector<Cue> cues={})
        : sequence_{frames},frameTicks_(frameTicks),cues_(std::move(cues)) {
        if (!frames || !frameTicks || frameTicks>UINT64_MAX/frames)
            throw std::invalid_argument("Invalid timeline duration");
        std::uint64_t prev=0;
        for (const auto& cue:cues_) {
            if (cue.tick<prev || cue.tick>=duration()) throw std::invalid_argument("Invalid timeline cue");
            prev=cue.tick;
        }
    }
    std::uint64_t duration() const { return frameTicks_*sequence_.length; }
    void reset() { next_=0;time_=0; }
    template<class Emit>
    FrameSample sample(std::uint64_t tick,Emit emit) {
        time_=std::clamp(tick,time_,duration());
        while (next_<cues_.size() && cues_[next_].tick<=time_)
            emit(std::as_const(cues_[next_++].value));
        return sequence_.sample(time_/frameTicks_);
    }
    template<class Emit>
    FrameSample advance(std::uint64_t ticks,Emit emit) {
        return sample(time_+std::min(ticks,duration()-time_),std::move(emit));
    }
private:
    FrameSequence sequence_;
    std::uint64_t frameTicks_,time_{};
    std::size_t next_{};
    std::vector<Cue> cues_;
};

// A sampled script advances at most one frame on a host update, even after
// a stall. A stage can count pulses, elapsed intervals, intervals that also
// need a pulse, or confirmations with an optional timeout. releaseFirst waits
// for a held button to be released and starts its timeout at that release.
// See tests/vortex/timeline.cpp and the installed room's timing case.
enum class StageGate { pulse,interval,intervalOnPulse,confirm,releaseFirst };
struct StageChange {
    bool advanced{},entered{},complete{},confirmed{};
};

// Stage is the caller's identifier. Counter selects a floating-point time
// unit or an unsigned wrapping tick counter. Stages are owned, ordered and
// may repeat. The first frame is available immediately. Each frame, including
// the last, occupies a full interval. Single-threaded, independent of drawing.
template<class Stage,class Counter=double>
class StageSequence {
    static_assert(std::is_floating_point_v<Counter> ||
                  (std::is_unsigned_v<Counter> && !std::is_same_v<Counter,bool>));
public:
    struct Clip {
        Stage stage;
        unsigned frames=1;
        StageGate gate=StageGate::pulse;
        Counter interval{}; // Zero disables the timeout on a confirmation.
        bool inheritTime{}; // Keep time spent on the preceding clip's final interval or pulse sequence.
        Counter minimum{}; // Ignore early confirmations, even during a held-button release gate.
    };

    explicit StageSequence(Stage idle) : idle_(idle),terminal_(idle) {}
    void start(std::vector<Clip> clips,Stage terminal,bool held=false) {
        if (clips.empty()) throw std::invalid_argument("Missing stages");
        for (const auto& clip:clips) {
            const bool waitsForInput = clip.gate == StageGate::confirm || clip.gate == StageGate::releaseFirst;
            const bool timed = clip.gate == StageGate::interval || clip.gate == StageGate::intervalOnPulse;
            if (!clip.frames || !valid(clip.interval) || !valid(clip.minimum) ||
                (clip.minimum != 0 && !waitsForInput) || (timed && clip.interval == 0)) {
                throw std::invalid_argument("Invalid stage duration");
            }
        }
        clips_=std::move(clips);
        terminal_=terminal;
        restart(held);
    }
    void reset() { clips_.clear();terminal_=idle_;restart(); }
    void restart(bool held=false) { index_=0;frame_=0;time_=0;armed_=!held;pending_=false; }
    // Optional explicit publication barrier, including on the terminal image.
    // The host acknowledges once per delivered image, independently of redraws.
    // Discard input and elapsed time while pending. Restart cancels the barrier.
    void awaitPresentation() { pending_=true; }
    void presented() { pending_=false; }
    bool pending() const { return pending_; }
    bool playing() const { return index_<clips_.size(); }
    Stage stage() const { return playing()?clips_[index_].stage:terminal_; }
    std::size_t index() const { return index_; } // Zero-based clip, size on completion.
    unsigned frame() const { return frame_; }
    Counter time() const { return time_; }

    // Interval-only cascade. When a clip ends, announce the new stage
    // (including terminal) and reapply the same full delta to the next
    // interval clip. Stop at a frame inside a clip, a presentation barrier
    // or a different gate. inheritTime has its usual meaning. The synchronous
    // callback observes entry before the next step and must not restart or
    // advance the sequence. A throwing callback leaves that entry committed.
    template<class Enter>
    void advanceIntervals(Counter elapsed,Enter enter) {
        if (!valid(elapsed)) throw std::invalid_argument("Invalid stage time");
        while (playing() && clips_[index_].gate==StageGate::interval && advance(elapsed).entered)
            enter(stage());
    }

    // Test input only at the current stage. A release consumes the sample.
    // Timeouts and interval steps discard excess time. Report completion
    // once, on entry to the terminal state. The published frame then reads 0.
    StageChange advance(Counter elapsed,bool pulse=true,bool pressed=false,bool held=false) {
        if (!valid(elapsed)) throw std::invalid_argument("Invalid stage time");
        if (!playing() || pending_) return {};
        const auto& clip=clips_[index_];
        const Counter next=Counter(time_+elapsed);
        if (!valid(next)) throw std::overflow_error("Stage time overflow");
        time_=next;
        bool confirmed=false;
        switch (clip.gate) {
        case StageGate::pulse:
            if (!pulse) return {};
            break;
        case StageGate::intervalOnPulse:
            if (!pulse) return {};
            [[fallthrough]];
        case StageGate::interval:
            if (time_<clip.interval) return {};
            break;
        case StageGate::releaseFirst:
            if (!armed_) {
                if (!held) {armed_=true;time_=0;}
                return {};
            }
            [[fallthrough]];
        case StageGate::confirm:
            confirmed=pressed && time_>=clip.minimum;
            if (!confirmed && (clip.interval == 0 || time_ < clip.interval)) return {};
            break;
        }
        armed_=!held;
        if (++frame_<clip.frames) {
            if (clip.gate!=StageGate::pulse) time_=0;
            return {true,false,false,confirmed};
        }
        frame_=0;
        ++index_;
        if (!playing() || !clips_[index_].inheritTime) time_=0;
        return {true,true,!playing(),confirmed};
    }
private:
    static bool valid(Counter t) {
        if constexpr (std::is_floating_point_v<Counter>) return std::isfinite(t) && t>=0;
        return true;
    }
    std::vector<Clip> clips_;
    Stage idle_,terminal_;
    std::size_t index_{};
    unsigned frame_{};
    Counter time_{};
    bool armed_=true,pending_{};
};

// Separate frame selection and publication. A frame selected by the tick
// clock becomes visible on the next pulse (which may be the same sample).
// A late pulse never skips an image. With IntervalOrigin::selection, time
// waiting for the pulse counts towards the interval. With publication the
// interval starts on the pulse. The initial selection happens at start().
enum class IntervalOrigin { publication,selection };
enum class FrameAction { none,publish,reveal,complete };
template<class Tick=std::uint64_t>
class PulsedFrames {
    static_assert(std::is_unsigned_v<Tick> && !std::is_same_v<Tick,bool>);
public:
    struct Clip {
        unsigned length;
        Tick interval;
        IntervalOrigin origin=IntervalOrigin::publication;
        unsigned passes=1;
        unsigned revealPulses{}; // Additional pulses on the very first image.
        // Inclusive upper bound of a due interval. For a register compared
        // as a signed word, set to its greatest positive value.
        Tick maximum=std::numeric_limits<Tick>::max();
    };
    void start(Clip clip) {
        if (!clip.length || !clip.interval || !clip.passes || clip.interval>clip.maximum)
            throw std::invalid_argument("Invalid pulsed sequence");
        clip_=clip;
        restart();
    }
    void restart() {
        age_=0;
        frame_=pass_=reveal_=0;
        playing_=pending_=clip_.length!=0;
    }
    void reset() { *this={}; }
    bool playing() const { return playing_; }
    bool pending() const { return pending_; }
    bool revealing() const { return reveal_!=0; }
    // Zero-based selection, including while pending. Retain the last frame
    // and pass on completion. No image data is retained. The host samples
    // synchronously and may draw the last publication any number of times.
    unsigned frame() const { return frame_; }
    unsigned pass() const { return pass_; }
    // Tick arithmetic wraps in the chosen width. During a reveal, each
    // pulse produces a reveal event and elapsed ticks continue to accrue.
    // Once a published frame's interval expires, discard excess ticks.
    FrameAction advance(Tick elapsed,bool pulse) {
        if (!playing_) return FrameAction::none;
        age_=Tick(age_+elapsed);
        if (reveal_) {
            if (!pulse) return FrameAction::none;
            --reveal_;
            return FrameAction::reveal;
        }
        if (!pending_) {
            if (age_<clip_.interval || age_>clip_.maximum) return FrameAction::none;
            age_=0;
            if (frame_+1<clip_.length) ++frame_;
            else if (pass_+1<clip_.passes) {++pass_;frame_=0;}
            else {
                playing_=false;
                return FrameAction::complete;
            }
            pending_=true;
        }
        if (!pulse) return FrameAction::none;
        pending_=false;
        if (!frame_ && !pass_) reveal_=clip_.revealPulses;
        if (clip_.origin==IntervalOrigin::publication) age_=0;
        return FrameAction::publish;
    }
private:
    Clip clip_{};
    Tick age_{};
    unsigned frame_{},pass_{},reveal_{};
    bool pending_{},playing_{};
};

// Step towards a level in whole samples. Reversals start at the published
// value. Optionally keep the endpoint for one more sample before completion.
// advance invokes the callback once per completed transition. It can start
// a new transition with to() and unused samples then carry into that stage.
class FrameRamp {
public:
    FrameRamp(unsigned start,unsigned target,unsigned step,bool hold=false) : value_(start) {
        to(target,step,hold);
    }
    void to(unsigned target,unsigned step,bool hold=false) {
        if (!step) throw std::invalid_argument("Zero ramp step");
        target_=target;
        step_=step;
        hold_=hold;
        active_=true;
    }
    unsigned value() const { return value_; }
    bool active() const { return active_; }
    template<class Complete>
    void advance(std::uint64_t samples,Complete complete) {
        while (active_ && samples) {
            const std::uint64_t left=value_>target_ ? value_-target_ : target_-value_;
            const auto travel=left/step_+(left%step_!=0);
            const auto duration=left ? travel+hold_ : 1;
            if (samples<duration) {
                // A held endpoint occupies the final sample separately.
                advanceToFrame(value_,target_,unsigned(std::min(left,samples*step_)));
                return;
            }
            samples-=duration;
            value_=target_;
            active_=false;
            complete(target_);
        }
    }
private:
    unsigned value_,target_{},step_{};
    bool hold_{},active_{};
};

// Ordered reveals followed by independent looping animations. The next track
// starts during the terminal sample of its predecessor. Publish the current
// pose before advancing. A false pulse freezes loops but not reveals. The
// selector and visitor are borrowed during one update, in ascending slot order.
struct RevealTrack { unsigned revealFrames,loopFrames; };
template<std::size_t N>
class RevealSequence {
public:
    void reset() { *this={}; }
    template<class Select,class Publish>
    void advance(bool pulse,Select select,Publish publish) {
        for (std::size_t i=0;i<active_;++i) {
            const RevealTrack track=select(i);
            if (!track.revealFrames || !track.loopFrames)
                throw std::invalid_argument("Empty reveal track");
            auto& stage=stages_[i];
            publish(i,stage.revealing,stage.frame);
            if (stage.revealing) {
                if (++stage.frame==track.revealFrames) {
                    stage={false,0};
                    if (active_<N) ++active_;
                }
            } else if (pulse) stage.frame=stepLoop(stage.frame,track.loopFrames);
        }
    }
private:
    struct Stage { bool revealing=true;unsigned frame{}; };
    std::array<Stage,N> stages_{};
    std::size_t active_=N ? 1 : 0;
};
}
