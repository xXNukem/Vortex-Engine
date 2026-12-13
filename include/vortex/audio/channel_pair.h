#pragma once
#include "vortex/audio/mixer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace vortex::audio {

struct ChannelCue {
    unsigned channel{};
    std::optional<std::size_t> sample; // Empty stops just this channel immediately.
    PlayOptions options{};
};

// Independently replaceable cues at one common source rate. Each channel
// retains its mixer gain/envelope semantics. Mix in channel order, saturating
// after each addition. The channel set owns a single immutable PCM bank.
// Serialize control and render; rendering to the caller's mono float buffer
// allocates no memory. Coverage: tests/vortex/audio_consumer.cpp.
template<std::size_t Count>
class ChannelMixer {
    static_assert(Count != 0, "A cue mixer needs at least one channel");
public:
    explicit ChannelMixer(MixerConfig config) : ChannelMixer(config,std::make_index_sequence<Count>{}) {}

    // Replace the bank off the audio callback, clearing all playheads and
    // counters. Allocation failure propagates with every channel silenced.
    void setSamples(std::vector<Sample> samples) {
        try {
            channels_[0].setSamples(std::move(samples));
            for (std::size_t i=1;i<Count;++i) channels_[i].setBank(channels_[0].samples_);
        } catch (...) {
            for (auto& channel:channels_) channel.setBank({});
            throw;
        }
    }

    // Direct queries and replacements throw out_of_range for invalid channels.
    bool replace(unsigned channel,std::optional<std::size_t> sample,PlayOptions options={}) {
        return channels_.at(channel).replace(sample,options);
    }
    bool active(unsigned channel) const { return channels_.at(channel).active()!=0; }

    // Read the borrowed batch in order. A translator can map each native
    // command to a ChannelCue. Missing channels are ignored, bad samples
    // silence their channel. Process the rest and report false on either error.
    template<class Range,class Translate>
    bool cues(const Range& commands,Translate translate) {
        bool ok=true;
        for (const auto& command:commands) {
            const ChannelCue cue=translate(command);
            if (cue.channel>=Count || !replace(cue.channel,cue.sample,cue.options)) ok=false;
        }
        return ok;
    }
    template<class Range> bool cues(const Range& commands) {
        return cues(commands,[](const ChannelCue& cue){ return cue; });
    }

    void render(float* output,std::size_t frames) {
        channels_[0].render(output,frames);
        if constexpr (Count>1) {
            std::array<float,512> scratch;
            while (frames) {
                const auto count=std::min(frames,scratch.size());
                for (std::size_t i=1;i<Count;++i) {
                    channels_[i].render(scratch.data(),count);
                    addSaturated(output,scratch.data(),count);
                }
                frames-=count;
                output+=count;
            }
        }
    }

private:
    template<std::size_t... I>
    ChannelMixer(MixerConfig config,std::index_sequence<I...>)
        : channels_{(static_cast<void>(I),Mixer(config))...} {}
    std::array<Mixer,Count> channels_;
};

using ChannelPair=ChannelMixer<2>;

} // namespace vortex::audio
