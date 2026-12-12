#pragma once
#include "vortex/audio/mixer.h"

namespace vortex::audio {
// Two independently replaceable mono channels. Each channel retains its mixer
// gain/envelope semantics. Saturation follows the two individual mixes.
// Install samples off the audio callback. Serialize control with render when
// feeding a device. Rendering allocates no memory.
class ChannelPair {
public:
    explicit ChannelPair(MixerConfig config) : channels_{Mixer(config),Mixer(config)} {}
    void setSamples(std::vector<Sample> samples) {
        channels_[0].setSamples(samples);
        channels_[1].setSamples(std::move(samples));
    }
    bool replace(unsigned channel,std::optional<std::size_t> sample,PlayOptions options={}) {
        return channels_.at(channel).replace(sample,options);
    }
    bool active(unsigned channel) const { return channels_.at(channel).active()!=0; }
    void render(float* output,std::size_t frames) {
        std::array<float,512> scratch;
        while (frames) {
            const auto count=std::min(frames,scratch.size());
            channels_[0].render(output,count);
            channels_[1].render(scratch.data(),count);
            addSaturated(output,scratch.data(),count);
            frames-=count;
            output+=count;
        }
    }
private:
    std::array<Mixer,2> channels_;
};
}
