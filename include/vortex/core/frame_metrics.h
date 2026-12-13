#pragma once
#include <array>
#include <cmath>
#include <optional>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace vortex {

// Count updates in a fixed sampling window in seconds. The first window
// starts at zero. Close elapsed windows before counting the current update,
// preserving the fractional remainder. Only the last closed count is returned.
// reload is the initial counter at every later boundary, including empty
// windows. Counts wrap at the native unsigned width. Invalid deltas throw
// before mutation. The simulation owns the clock, independent of presentation.
class WindowCounter {
public:
    explicit WindowCounter(double period,unsigned reload=0) : period_(period),reload_(reload) {
        if (!(period>0) || !std::isfinite(period)) throw std::invalid_argument("Invalid sampling window");
    }
    std::optional<unsigned> record(double elapsed) {
        const double next=phase_+elapsed;
        if (!(elapsed>=0) || !std::isfinite(next)) throw std::invalid_argument("Invalid sample interval");
        std::optional<unsigned> closed;
        if (next>=period_) {
            closed=next>=period_*2 ? reload_ : count_;
            phase_=std::fmod(next,period_);
            count_=reload_;
        } else phase_=next;
        ++count_;
        return closed;
    }
private:
    double period_,phase_{};
    unsigned reload_,count_{};
};

// Measure successful presentations. Timestamps and the reporting period
// use nanoseconds. Ignore repeated and backwards intervals, anchoring at
// the new sample. Reset discards only the open interval (e.g. on focus loss).
class PresentRate {
public:
    explicit PresentRate(std::uint64_t intervalNs) : interval_(intervalNs) {
        if (!interval_) throw std::invalid_argument("Invalid rate interval");
    }
    void recordPresent(std::uint64_t now) {
        if (anchored_ && now>previous_) {
            const auto dt=now-previous_;
            ++frames_;
            if (dt>=interval_-elapsed_) {
                fps_=double(frames_)*1e9/(double(elapsed_)+double(dt));
                frames_=elapsed_=0;
            } else elapsed_+=dt;
        }
        anchored_=true;
        previous_=now;
    }
    double value() const { return fps_; }
    void resetInterval() { elapsed_=frames_=0;anchored_=false; }
private:
    std::uint64_t interval_,previous_{},elapsed_{},frames_{};
    bool anchored_{};
    double fps_{};
};

// Exclusive per-renderer measurements. The supplied nonthrowing clock
// returns nanoseconds. beginFrame clears the current stage counters. finish
// publishes a snapshot at most once per frame, even across a long stall.
// The FPS interval includes gaps between submitted frames. totalMs counts
// only open frame time. Overlapping stages saturate the residual at zero.
// A backwards clock discards the incomplete interval. reset clears everything.
// Timestamps, counters and sums must fit in uint64_t.
template<std::size_t Stages>
class FrameMetrics {
public:
    using Clock=std::uint64_t(*)();
    struct Snapshot {
        std::array<double,Stages> ms{};
        double totalMs{},otherMs{},fps{};
    };
    FrameMetrics(Clock clock,std::uint64_t intervalNs) : clock_(clock),interval_(intervalNs) {
        if (!clock_ || !interval_) throw std::invalid_argument("Invalid profiling clock");
    }
    const Snapshot& snapshot() const { return displayed_; }
    const auto& frameSamplesNs() const { return frame_; }
    void beginFrame() {
        frame_.fill(0);
        start_=clock_();
        active_=true;
    }
    // A null observer disables instrumentation. Invalid stage IDs throw
    // before recording. The owner must outlive scopes on the same thread.
    static void addSample(FrameMetrics* owner,std::size_t stage,std::uint64_t durationNs) {
        if (owner) owner->frame_.at(stage)+=durationNs;
    }
    class Scope {
    public:
        Scope(FrameMetrics* owner,std::size_t stage)
            : duration_(owner ? &owner->frame_.at(stage) : nullptr),
              clock_(owner ? owner->clock_ : nullptr),start_(clock_ ? clock_() : 0) {}
        ~Scope() {
            if (clock_) {
                const auto now=clock_();
                if (now>=start_) *duration_+=now-start_;
            }
        }
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
    private:
        std::uint64_t* duration_;
        Clock clock_;
        std::uint64_t start_;
    };
    void reset() {
        frame_.fill(0);
        sums_.fill(0);
        samples_=total_=0;
        active_=anchored_=false;
        displayed_={};
    }
    bool finish() {
        if (!active_) return false;
        active_=false;
        const auto now=clock_();
        if (now<start_ || (anchored_ && start_<lastEnd_)) {
            sums_.fill(0);
            samples_=total_=0;
            anchored_=false;
            return false;
        }
        if (!anchored_) { origin_=start_;anchored_=true; }
        lastEnd_=now;
        total_+=now-start_;
        for (std::size_t i=0;i<Stages;++i) sums_[i]+=frame_[i];
        ++samples_;
        const auto elapsed=now-origin_;
        if (elapsed<interval_) return false;
        const double factor=1e-6/double(samples_);
        std::uint64_t other=total_;
        for (std::size_t i=0;i<Stages;++i) {
            displayed_.ms[i]=double(sums_[i])*factor;
            other=other>sums_[i] ? other-sums_[i] : 0;
        }
        displayed_.totalMs=double(total_)*factor;
        displayed_.otherMs=double(other)*factor;
        displayed_.fps=double(samples_)*1e9/double(elapsed);
        sums_.fill(0);
        samples_=total_=0;
        origin_=now;
        return true;
    }
private:
    Clock clock_;
    std::uint64_t interval_;
    Snapshot displayed_{};
    std::array<std::uint64_t,Stages> frame_{},sums_{};
    std::uint64_t start_{},origin_{},lastEnd_{},total_{},samples_{};
    bool active_{},anchored_{};
};
}
