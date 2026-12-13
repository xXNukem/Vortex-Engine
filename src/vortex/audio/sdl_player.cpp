#include "vortex/audio/sdl_player.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace vortex::audio {
Player::Player(MixerConfig config) : mixer_(config) {}
Player::~Player() { close(); }

bool Player::open(int rate, std::vector<Sample> samples, std::string& error)
{
    close();
    error.clear();
    if (rate <= 0) {
        error = "Audio source rate must be positive";
        return false;
    }
    mixer_.setSamples(std::move(samples));
    const bool opened = output_.open(rate, 1.f, [](void* context, float* buffer, int frames) {
        static_cast<Mixer*>(context)->render(buffer, frames);
    }, &mixer_, error);
    if (!opened) mixer_.setSamples({});
    return opened;
}

void Player::close()
{
    output_.close();
    mixer_.setSamples({});
}

OutputStream::~OutputStream() { close(); }

bool OutputStream::open(int rate, float gain, Produce produce, void* context, std::string& error)
{
    if (!produce) {
        close();
        error = "Missing audio producer";
        return false;
    }
    return openDevice(rate, gain, produce, context, error);
}

bool OutputStream::openQueue(int rate, float gain, std::string& error)
{
    return openDevice(rate, gain, nullptr, nullptr, error);
}

bool OutputStream::openDevice(int rate, float gain, Produce produce, void* context, std::string& error)
{
    close();
    error.clear();
    if (rate <= 0 || !std::isfinite(gain) || gain < 0.f) {
        error = "Audio output needs a positive source rate and nonnegative finite gain";
        return false;
    }
    produce_ = produce;
    context_ = context;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        error = SDL_GetError();
        close();
        return false;
    }
    initialized_ = true;
    const SDL_AudioSpec spec{SDL_AUDIO_F32,1,rate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&spec,produce ? feed : nullptr,this);
    if (!stream_ || !SDL_SetAudioStreamGain(stream_, gain) || (produce && !SDL_ResumeAudioStreamDevice(stream_))) {
        error = SDL_GetError();
        close();
        return false;
    }
    return true;
}

namespace {
bool validPCM(const float* pcm, std::size_t frames)
{
    return (!frames || pcm) && frames <= std::numeric_limits<int>::max() / sizeof(float);
}
}

bool OutputStream::enqueue(const float* pcm, std::size_t frames)
{
    return stream_ && !produce_ && validPCM(pcm, frames) &&
           (!frames || SDL_PutAudioStreamData(stream_, pcm, int(frames * sizeof(float))));
}

bool OutputStream::startQueue(const float* pcm, std::size_t frames, std::string& error)
{
    error.clear();
    if (!stream_ || produce_) {
        error = "No open audio queue";
        return false;
    }
    if (!validPCM(pcm, frames)) error = "Invalid queued PCM";
    else if (enqueue(pcm, frames) && resume()) return true;
    else error = SDL_GetError();
    close();
    return false;
}

bool OutputStream::replace(const float* pcm, std::size_t frames)
{
    if (!stream_ || produce_ || !validPCM(pcm, frames) || !lock()) return false;
    const bool ok = clearQueue() && enqueue(pcm, frames);
    unlock();
    return ok;
}

std::optional<std::size_t> OutputStream::queuedFrames() const
{
    if (!stream_ || produce_) return std::nullopt;
    const int bytes = SDL_GetAudioStreamQueued(stream_);
    if (bytes < 0) return std::nullopt;
    return std::size_t(bytes) / sizeof(float);
}

bool OutputStream::resume()
{
    return stream_ && SDL_ResumeAudioStreamDevice(stream_);
}

bool OutputStream::clearQueue()
{
    return stream_ && !produce_ && SDL_ClearAudioStream(stream_);
}

bool OutputStream::setGain(float gain)
{
    return stream_ && SDL_SetAudioStreamGain(stream_, gain);
}

void OutputStream::close()
{
    if (stream_) {
        // Setting a null callback waits for any running callback to finish.
        SDL_SetAudioStreamGetCallback(stream_,nullptr,nullptr);
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
    }
    produce_ = nullptr;
    context_ = nullptr;
    if (initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    initialized_ = false;
}

void SDLCALL OutputStream::feed(void* userdata, SDL_AudioStream* stream, int additional, int)
{
    auto& output = *static_cast<OutputStream*>(userdata);
    std::array<float,512> buffer{};
    // SDL holds the stream lock while invoking the callback. The producer
    // uses a fixed scratch buffer and submits it through the SDL stream.
    while (additional > 0) {
        const int frames = std::min<int>(buffer.size(),(additional-1)/int(sizeof(float))+1);
        output.produce_(output.context_, buffer.data(), frames);
        if (!SDL_PutAudioStreamData(stream,buffer.data(),frames * int(sizeof(float)))) return;
        additional -= frames * int(sizeof(float));
    }
}

bool OutputStream::lock() { return stream_ && SDL_LockAudioStream(stream_); }
void OutputStream::unlock() { SDL_UnlockAudioStream(stream_); }
bool Player::play(std::size_t id, PlayOptions options)
{
    if (!output_.lock()) return false;
    const bool result = mixer_.play(id,options);
    output_.unlock();
    return result;
}
bool Player::trigger(std::size_t id, Trigger mode, bool active, PlayOptions options)
{
    bool started = false;
    output_.withLock([&] { started = mixer_.trigger(id,mode,active,options); });
    return started;
}
void Player::stop(std::size_t id)
{
    if (!output_.lock()) return;
    mixer_.stop(id);
    output_.unlock();
}
void Player::stopAll() { output_.withLock([&] { mixer_.stopAll(); }); }
void Player::setVolume(float volume)
{
    if (!output_.lock()) return;
    mixer_.setVolume(volume);
    output_.unlock();
}
void Player::pause(bool paused) { output_.pause(paused); }
void OutputStream::pause(bool paused)
{
    if (stream_) {
        if (paused) SDL_PauseAudioStreamDevice(stream_);
        else resume();
    }
}
std::size_t Player::sampleCount() const { return mixer_.sampleCount(); }
std::size_t Player::activeVoices()
{
    if (!output_.lock()) return 0;
    const auto count = mixer_.active();
    output_.unlock();
    return count;
}
std::optional<PlaybackStats> Player::statistics(std::size_t id)
{
    if (!output_.lock()) return std::nullopt;
    const auto stats = mixer_.statistics(id);
    output_.unlock();
    return stats;
}

bool Player::playing(std::size_t id)
{
    if (!output_.lock()) return false;
    const bool active = mixer_.playing(id);
    output_.unlock();
    return active;
}
} // namespace vortex::audio
