#pragma once
#include "vortex/core/frame_sequence.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::animation {
using Id = std::uint32_t;
enum class Mode { loop, once, pingPong, random, manual };

// Image is a leaf handle in a caller-owned catalog. Duration is in microseconds.
// The clip never owns pixels. Zero is a valid image handle.
struct Frame {
    Id image{};
    std::uint32_t us = 100000;
    bool operator==(Frame b) const { return image==b.image && us==b.us; }
};
struct Options {
    Mode mode = Mode::loop;
    bool reverse{}, autoplay=true;
    double speed=1, phase=0;
    Id start{}, seed=1;
    bool operator==(const Options& b) const {
        return mode==b.mode && reverse==b.reverse && autoplay==b.autoplay && speed==b.speed &&
               phase==b.phase && start==b.start && seed==b.seed;
    }
};
struct Sample {
    Id frame{}, image{};
    double progress{};
    bool complete{};
    bool returning{}; // Reverse traversal, including the return leg of ping-pong.
};

// Uniform rates are an editing operation. Once converted, durations alone
// determine the clock. Speed scales elapsed time, never individual durations.
inline std::uint32_t interval(double fps) {
    if (!std::isfinite(fps) || fps<.001 || fps>1000000)
        throw std::invalid_argument("Invalid image rate");
    return std::uint32_t(std::round(1000000./fps));
}

// Uniform discrete selection for native clocks. The consumer supplies phase,
// delay and table order. No conversion to a rendering clock or float.
inline unsigned tickFrame(std::uint64_t tick, unsigned count, unsigned period=1,
                          std::uint64_t initial=0, bool reverse=false) {
    if (!count || !period) throw std::invalid_argument("Invalid animation tick interval");
    return FrameSequence{count,Playback::loop,reverse}.sample((tick/period)%count+initial%count).frame;
}
inline std::size_t progressFrame(double fraction,std::size_t count) {
    if (!count || !(fraction>0)) return 0;
    return fraction>=1 ? count-1 : std::min(count-1,std::size_t(fraction*count));
}
// Uniform directions in turns with a caller-selected zero and winding.
inline unsigned direction(double turns,unsigned count) {
    if (!std::isfinite(turns) || !count) throw std::invalid_argument("Invalid direction");
    const double t=turns-std::floor(turns);
    return unsigned(std::uint64_t(t*count+.5)%count);
}
inline std::uint32_t mix(std::uint32_t n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    return n ^ (n >> 16);
}
inline double phaseFor(Id seed,std::uint64_t instance) {
    return mix(seed ^ mix(Id(instance)) ^ Id(instance>>32)) / 4294967296.;
}

// Immutable after construction. Safe to share for concurrent const sampling.
// Time zero is the first traversal position (last image when reversed).
// start counts positions along that traversal. Random uses a seeded shuffle
// without replacement. Ping-pong endpoints each occupy exactly one interval.
class Clip {
public:
    explicit Clip(std::vector<Frame> frames,Options options={})
        : frames_(std::move(frames)), options_(options) {
        const auto n=frames_.size();
        if (!n || n>65536 || options.start>=n || options.mode>Mode::manual ||
            !std::isfinite(options.phase) || options.phase<0 || options.phase>1 ||
            !(options.speed>=0 && options.speed<=10000))
            throw std::invalid_argument("Invalid animation settings or frame count");
        const auto count=options.mode==Mode::pingPong && n>1 ? 2*(n-1) : n;
        order_.reserve(count);
        ends_.reserve(count);
        const FrameSequence sequence{unsigned(n),Playback::reflect,options.reverse};
        for (std::size_t i=0;i<count;++i) order_.push_back(sequence.sample(i).frame);
        if (options.mode==Mode::random) {
            for (Id i=Id(n);i>1;--i) std::swap(order_[i-1],order_[mix(i+options.seed)%i]);
        }
        for (auto index:order_) {
            if (!frames_[index].us) throw std::invalid_argument("Frame duration must be positive");
            total_+=frames_[index].us;
            ends_.push_back(total_);
        }
    }
    const std::vector<Frame>& frames() const { return frames_; }
    const Options& options() const { return options_; }
    double duration() const { return double(total_)*1e-6; }
    bool animated() const { return frames_.size()>1; }
    bool operator==(const Clip& b) const { return options_==b.options_ && frames_==b.frames_; }

    // Absolute position in the traversal. Direct seeking includes the endpoint.
    Sample seek(double fraction) const {
        if (!std::isfinite(fraction)) throw std::invalid_argument("Invalid animation progress");
        return at(std::clamp(fraction,0.,1.)*total_,true);
    }
    Sample select(Id index) const {
        if (index>=frames_.size()) throw std::out_of_range("Animation frame");
        const auto i=std::find(order_.begin(),order_.end(),index)-order_.begin();
        return at(begin(i),true);
    }
    // Elapsed seconds from a shared simulation epoch. Offset is in turns.
    // force permits an explicit Play command for a non-autoplay clip.
    Sample sample(double seconds,double offset=0,bool force=false) const {
        if (!std::isfinite(seconds) || seconds<0 || !std::isfinite(offset))
            throw std::invalid_argument("Invalid animation clock");
        if (!animated()) return {0,frames_.front().image,0,false};
        const auto& o=options_;
        if (o.mode==Mode::manual || (!o.autoplay && !force)) seconds=0;
        const double start=begin(o.start)+(o.phase+std::fmod(offset,1.))*total_;
        return position(start,seconds);
    }
    Sample position(double startUs,double elapsed) const {
        if (!std::isfinite(startUs) || !std::isfinite(elapsed) || elapsed<0)
            throw std::invalid_argument("Invalid animation position");
        const auto rate=options_.speed*1000000.;
        const bool once=options_.mode==Mode::once;
        if (rate>0 && elapsed>0) {
            if (once) {
                if (elapsed>=(double(total_)-startUs)/rate) return at(total_,true);
            } else elapsed=std::fmod(elapsed,double(total_)/rate);
            startUs+=elapsed*rate;
        }
        return at(startUs,once);
    }
private:
    double begin(std::size_t i) const { return i ? double(ends_[i-1]) : 0; }
    Sample at(double us,bool clamp) const {
        const auto end=double(total_);
        us=clamp?std::clamp(us,0.,end):std::fmod(us,end);
        if (us<0) us+=end;
        // Stabilize accumulated sub-nanosecond arithmetic at tick boundaries.
        us=std::round(us*1000.)*.001;
        if (!clamp && us>=end) us=0;
        const auto p=std::upper_bound(ends_.begin(),ends_.end(),us);
        const auto ordinal=order_[p==ends_.end()?order_.size()-1:std::size_t(p-ends_.begin())];
        const bool back=options_.mode==Mode::pingPong && std::size_t(p-ends_.begin())>=frames_.size();
        return {ordinal,frames_[ordinal].image,us/end,us>=end && options_.mode==Mode::once,
                back!=options_.reverse};
    }
    std::vector<Frame> frames_;
    Options options_;
    std::vector<Id> order_;
    std::vector<std::uint64_t> ends_;
    std::uint64_t total_{};
};

// Independent mutable cursor. Its immutable clip must outlive it. Rebind on
// replacement. Use one owner, then publish Sample values to render workers.
class Player {
public:
    explicit Player(const Clip& clip,double phase=0):clip_(&clip),phase_(phase) { restart(); }
    Player(Clip&&,double=0)=delete;
    Player(const Clip&&,double=0)=delete;
    void restart() {
        reset(clip_->sample(0,phase_));
        paused_=!clip_->options().autoplay || value_.complete;
    }
    void pause() { paused_=true; }
    void play() { paused_=value_.complete; }
    bool paused() const { return paused_; }
    Sample current() const { return value_; }
    double time() const { return value_.progress*clip_->duration(); }
    void seek(double fraction) { reset(clip_->seek(fraction)); if (value_.complete) pause(); }
    void select(Id index) { reset(clip_->select(index)); }
    void step(bool previous=false) {
        select(stepLoop(value_.frame,unsigned(clip_->frames().size()),previous));
    }
    Sample advance(double dt) {
        if (!std::isfinite(dt) || dt<0) throw std::invalid_argument("Invalid animation delta");
        if (paused_ || !clip_->animated() || clip_->options().mode==Mode::manual ||
            !clip_->options().speed || !dt || value_.complete) return value_;
        const double corrected=dt-compensation_, next=elapsed_+corrected;
        if (!std::isfinite(next)) throw std::overflow_error("Animation time overflow");
        compensation_=(next-elapsed_)-corrected;
        elapsed_=next;
        value_=clip_->position(origin_,elapsed_);
        if (value_.complete) paused_=true;
        if (elapsed_>86400) reset(value_);
        return value_;
    }
private:
    void reset(Sample s) {
        value_=s;
        origin_=time()*1e6;
        elapsed_=compensation_=0;
    }
    const Clip* clip_;
    double phase_{},origin_{},elapsed_{},compensation_{};
    bool paused_{};
    Sample value_{};
};
}
