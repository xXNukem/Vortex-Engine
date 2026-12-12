#pragma once

#include "vortex/audio/mixer.h"
#include <string>
#include <SDL3/SDL_audio.h>

namespace vortex::audio {
// Owns a mono float SDL output device. Serialize lifecycle calls. The producer
// fills exactly frames samples on the audio thread, with the stream locked.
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
    void stop(std::size_t id);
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
} // namespace vortex::audio
