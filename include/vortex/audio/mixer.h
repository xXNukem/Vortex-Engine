#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vortex::audio {

// Combine two borrowed mono float buffers after their individual mixes, clamping each sum once.
inline void addSaturated(float* output,const float* input,std::size_t count) {
    for(std::size_t i=0;i<count;++i) output[i]=std::clamp(output[i]+input[i],-1.f,1.f);
}

// Gain and symmetric endpoint ramps. Endpoints carry 1/rampFrames of gain;
// overlapping ramps use the lesser weight, including for one-frame samples.
inline void prepareOneShot(const std::vector<float>& source,std::vector<float>& output,
                           float gain,std::size_t rampFrames) {
    output.resize(source.size());
    for (std::size_t i=0;i<source.size();++i) {
        const auto distance=std::min(i+1,source.size()-i);
        const float envelope=rampFrames ? std::min(1.f,float(distance)/float(rampFrames)) : 1.f;
        output[i]=source[i]*gain*envelope;
    }
}
template<std::size_t N>
std::array<float,N> pcm16ToFloat(const std::array<std::int16_t,N>& source) {
    std::array<float,N> output{};
    for (std::size_t i=0;i<N;++i) output[i]=float(source[i])/32768.f;
    return output;
}

// Compose procedural mono PCM off the audio callback. Offsets and lengths
// in seconds are truncated independently to whole frames at the common rate
// (Hz). Non-finite/negative times and nonpositive rates throw invalid_argument.
// Coverage: tests/vortex/audio_consumer.cpp.
class MonoTrack {
public:
    MonoTrack(int rate,double seconds);
    // Add each layer in call order. Sample receives local seconds from zero
    // in ascending order, only for frames inside the track. Borrowed for this
    // call; exceptions propagate with preceding samples already mixed.
    template<class Signal>
    void mix(double offset,double duration,Signal signal) {
        const auto start=frames(offset);
        const auto length=frames(duration);
        if (start>=pcm_.size()) return;
        const auto count=std::min(length,pcm_.size()-start);
        for (std::size_t i=0;i<count;++i)
            pcm_[start+i]+=static_cast<float>(signal(double(i)/rate_));
    }
    // Clamp once to [-limit,+limit] and transfer the buffer, leaving an
    // empty track. limit must be finite and in [0,1].
    std::vector<float> finish(float limit=1.f);
private:
    std::size_t frames(double seconds) const;
    int rate_;
    std::vector<float> pcm_;
};

struct Loop {
    std::size_t begin;
    std::size_t end;      // Exclusive boundary of subsequent passes.
    std::size_t firstEnd; // Exclusive boundary of the initial pass, from frame zero.
};

struct Sample {
    // Mono float PCM at the consumer's common source rate.
    std::vector<float> pcm;
    float gain = 1.0f;
    std::optional<Loop> loop;
};

struct MixerConfig {
    std::size_t voiceCount;
    unsigned rampFrames; // Zero disables the fade; a stop then emits silence immediately.
    float masterVolume = 1.0f;
};

struct PlayOptions {
    bool repeat = false; // Repeat the whole sample when no sample loop is used.
    bool useSampleLoop = true;
    bool restartExisting = false;
    std::optional<float> gain; // Overrides the sample gain for this voice.
};

// Admission policy for a signal sampled on the control thread.
enum class Trigger {
    ifIdle,           // Pulse only. Ignore a duplicate while playing or releasing.
    oncePerActivation,// Latch a successful start until false. Let the sound finish.
    sustain           // Retry while true and idle. On deactivation release this ID.
};

struct PlaybackStats {
    std::size_t decodedFrames = 0;
    std::uint64_t requests = 0, started = 0, sourceFrames = 0;
    std::uint64_t wraps = 0, completed = 0, stopped = 0;
};

class Mixer {
public:
    explicit Mixer(MixerConfig config);
    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;
    // Replacing the samples clears voices and resets statistics.
    void setSamples(std::vector<Sample> samples);
    bool play(std::size_t id, PlayOptions options = {});
    // Sample one level signal per ID. Returns true only for a new start.
    // Rejected starts (including full voice pools) can be retried on the next
    // active sample. A suppressed pulse never increments requests. Use play()
    // for independent overlapping instances. See tests/vortex/audio_consumer.cpp.
    bool trigger(std::size_t id, Trigger mode, bool active = true, PlayOptions options = {});
    // Replace all voices on this mixer with one cue, or stop on an empty
    // request. Independent mixers retain their playheads.
    bool replace(std::optional<std::size_t> id,PlayOptions options={}) {
        clear();
        return !id || play(*id,options);
    }
    void stop(std::size_t id);
    // Release every voice through its envelope and reset all trigger latches.
    void stopAll();
    void clear();
    void setVolume(float volume);
    std::size_t sampleCount() const;
    std::size_t active() const;
    bool playing(std::size_t id) const;
    std::optional<PlaybackStats> statistics(std::size_t id) const;
    void render(float* output, std::size_t frames);

private:
    struct Voice {
        const float* pcm = nullptr;
        PlaybackStats* stats = nullptr;
        const Loop* loop = nullptr;
        std::size_t id = 0, cursor = 0, boundary = 0;
        unsigned envelopeFrames = 0;
        float gain = 1.0f;
        bool looping = false, releasing = false;
    };
    float next(Voice& voice);

    template<std::size_t> friend class ChannelMixer;
    using Bank = std::shared_ptr<const std::vector<Sample>>;
    void setBank(Bank samples);

    Bank samples_;
    std::vector<bool> requested_;
    std::vector<Voice> voices_;
    std::vector<PlaybackStats> statistics_;
    float volume_ = 1.0f;
    unsigned rampFrames_;
    float ramp_;
    float normalization_;
};

} // namespace vortex::audio
