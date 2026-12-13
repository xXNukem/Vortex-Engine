#pragma once

#include "vortex/audio/channel_pair.h"
#include <SDL3/SDL_audio.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vortex::audio {
// Owns a mono float SDL output device. Serialize lifecycle calls. The producer
// fills exactly frames samples on the audio thread with the stream locked
// and must not throw across the SDL callback.
// Its context must remain valid until close returns. Use lock/unlock for
// atomic control updates shared with the producer, never across close().
class OutputStream {
public:
    using Produce = void (*)(void* context, float* buffer, int frames);
    OutputStream() = default;
    ~OutputStream();
    OutputStream(const OutputStream&) = delete;
    OutputStream& operator=(const OutputStream&) = delete;
    // Open at the source sample rate and linear stream gain, replacing any
    // previous device. On failure the device is closed and error is populated.
    bool open(int rate, float gain, Produce produce, void* context, std::string& error);
    // Queue mode opens paused. PCM is copied before enqueue/replace returns.
    // Serialize control calls on the owner thread. Failure is reported as false.
    bool openQueue(int rate, float gain, std::string& error);
    // Prime the paused queue with optional PCM and start playback. Failure
    // closes this queue so the caller may reopen. Does not affect producers.
    bool startQueue(const float* pcm, std::size_t frames, std::string& error);
    bool enqueue(const float* pcm, std::size_t frames);
    bool replace(const float* pcm, std::size_t frames);
    bool clearQueue();
    // Pending source frames, or nullopt for a closed/callback stream or SDL error.
    std::optional<std::size_t> queuedFrames() const;
    bool resume(); // Report device start failure; pause(false) also resumes.
    bool setGain(float gain);
    bool ready() const { return stream_ != nullptr; }
    void close();
    void pause(bool paused);
    bool lock();
    template<class Apply> bool withLock(Apply apply) {
        if (!lock()) return false;
        struct Guard {
            OutputStream& stream;
            ~Guard() { stream.unlock(); }
        } guard{*this};
        apply();
        return true;
    }
    // Consume an ordered native cue batch atomically with respect to the producer.
    template<class Range,class Apply> bool control(const Range& commands,Apply apply) {
        return withLock([&] { for (const auto& command:commands) apply(command); });
    }
    void unlock(); // Only following a successful lock on this thread.
private:
    bool openDevice(int rate, float gain, Produce produce, void* context, std::string& error);
    static void SDLCALL feed(void*, SDL_AudioStream*, int, int);
    Produce produce_ = nullptr;
    void* context_ = nullptr;
    SDL_AudioStream* stream_ = nullptr;
    bool initialized_ = false;
};

class Player {
public:
    explicit Player(MixerConfig config);
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;
    // Lifecycle and control calls are serialized by the caller. SDL synchronizes
    // the producer callback with control calls while the device is open.
    bool open(int rate, std::vector<Sample> samples, std::string& error);
    void close();
    bool play(std::size_t id, PlayOptions options = {});
    // Run admission and any resulting playback change under one stream lock.
    bool trigger(std::size_t id, Trigger mode, bool active = true, PlayOptions options = {});
    void stop(std::size_t id);
    void stopAll();
    void setVolume(float volume);
    void pause(bool paused);
    std::size_t sampleCount() const;
    std::size_t activeVoices();
    bool playing(std::size_t id);
    std::optional<PlaybackStats> statistics(std::size_t id);
private:
    Mixer mixer_;
    OutputStream output_;
};

// Device-backed ChannelMixer. Serialize control/lifecycle on the owner thread.
// One lock covers a complete batch. A native translator runs synchronously
// under that lock and must not re-enter the player. A closed device rejects
// cues and reports no active channel. See tests/vortex/audio_sdl.cpp.
template<std::size_t Count>
class ChannelPlayer {
public:
    explicit ChannelPlayer(MixerConfig config) : channels_(config) {}
    // Mono source rate in Hz and linear device gain. Replace the previous
    // bank and device; failure leaves a closed, reusable player.
    bool open(int rate,float gain,std::vector<Sample> samples,std::string& error) {
        output_.close();
        channels_.setSamples(std::move(samples));
        if (output_.open(rate,gain,[](void* context,float* buffer,int frames) {
            static_cast<ChannelMixer<Count>*>(context)->render(buffer,std::size_t(frames));
        },&channels_,error)) return true;
        channels_.setSamples({});
        return false;
    }
    void close() {
        output_.close();
        channels_.setSamples({});
    }
    template<class Range,class... Translate>
    bool cues(const Range& commands,Translate... translate) {
        bool ok=false;
        return output_.withLock([&]{ ok=channels_.cues(commands,translate...); }) && ok;
    }
    bool active(unsigned index) {
        bool active=false;
        if (index<Count) output_.withLock([&]{ active=channels_.active(index); });
        return active;
    }
    void pause(bool paused) { output_.pause(paused); }
private:
    ChannelMixer<Count> channels_;
    OutputStream output_; // Stop the callback before destroying the mixer.
};

// Independent resident one-shots at potentially different mono PCM rates.
// Each slot owns its prepared PCM and one queue. Retriggering replaces only
// that queue. Serialize calls on the owner thread. Tests: audio_sdl.cpp.
template<std::size_t Count>
class QueuedSounds {
public:
    explicit QueuedSounds(float gain=1.f) : gain_(gain) {}
    // Replace a slot. Rates are in Hz, ramp in source frames. The linear
    // sample gain precedes the shared device gain. Missing/invalid samples
    // and device failures leave that slot closed and available for retry.
    bool load(std::size_t index,int rate,std::vector<float> pcm,float gain,
              std::size_t ramp,std::string& error) {
        if (index>=Count) { error="Invalid sound slot"; return false; }
        auto& slot=slots_[index];
        slot.stream.close();
        slot.pcm=std::vector<float>{};
        if (pcm.empty() || !std::isfinite(gain)) {
            error="Invalid one-shot sample";
            return false;
        }
        if (!slot.stream.openQueue(rate,gain_,error) ||
            !slot.stream.startQueue(nullptr,0,error)) return false;
        prepareOneShot(pcm,pcm,gain,ramp);
        slot.pcm=std::move(pcm);
        return true;
    }
    bool ready(std::size_t index) const { return index<Count && slots_[index].stream.ready(); }
    bool play(std::size_t index) {
        if (!ready(index)) return false;
        auto& slot=slots_[index];
        return slot.stream.replace(slot.pcm.data(),slot.pcm.size());
    }
    bool stop(std::size_t index) { return ready(index) && slots_[index].stream.clearQueue(); }
    // Remember the gain for future loads. Attempt all active slots even
    // after a failed device update and report false if any failed.
    bool setGain(float gain) {
        if (!std::isfinite(gain) || gain<0) return false;
        gain_=gain;
        bool ok=true;
        for (auto& slot:slots_)
            if (slot.stream.ready() && !slot.stream.setGain(gain)) ok=false;
        return ok;
    }
private:
    struct Slot { std::vector<float> pcm; OutputStream stream; };
    std::array<Slot,Count> slots_;
    float gain_;
};
} // namespace vortex::audio
