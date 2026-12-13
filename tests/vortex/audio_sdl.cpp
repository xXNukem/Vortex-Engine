#include "test_check.h"

#include "vortex/audio/sdl_player.h"

#include <SDL3/SDL.h>

#include <array>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using vortex_test::check;
}

int main()
{
    using namespace vortex::audio;
    try {
        check(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"), "Cannot select SDL dummy audio driver");
        Player player({2, 8});
        const std::vector<Sample> samples{{std::vector<float>(64, 0.25f), 1.0f, Loop{2, 62, 64}}};
        std::string error;
        const auto open = [&](Player& target) {
            if (!target.open(16000, samples, error)) throw std::runtime_error(error);
        };
        OutputStream queue;
        float pcm[]{0.2f, -0.2f};
        check(!queue.enqueue(pcm, 2) && !queue.openQueue(0, 1, error), "Invalid queue accepted");
        check(queue.openQueue(16000, 1, error) && queue.enqueue(pcm, 2) &&
              queue.queuedFrames() == 2 && queue.replace(pcm + 1, 1) &&
              queue.queuedFrames() == 1 && !queue.replace(nullptr, 1) &&
              queue.queuedFrames() == 1 && queue.clearQueue() && queue.queuedFrames() == 0, "Queue operations failed");
        queue.close();
        check(!queue.replace(pcm, 2), "Closed queue accepted samples");
        check(queue.openQueue(16000,1,error) && !queue.startQueue(nullptr,1,error) &&
              !error.empty() && !queue.ready(),"Invalid prime retained device");
        check(queue.openQueue(16000,1,error) && queue.startQueue(pcm,2,error) &&
              error.empty(),"Queue did not recover after bad input");
        queue.close();
        {
            QueuedSounds<3> sounds(.5f);
            check(sounds.load(0,48000,{1,-1,.5f},1,0,error) &&
                  sounds.load(1,5000,{.5f,.5f},.25f,32,error) &&
                  !sounds.load(2,5000,{},1,0,error) && !sounds.play(2) &&
                  !sounds.ready(3),"Partial independent bank failed");
            check(sounds.play(0) && sounds.play(1) && sounds.play(1) &&
                  sounds.stop(0) && sounds.setGain(.25f) && !sounds.setGain(-1),
                  "Independent queues or shared gain failed");
            check(!sounds.load(1,0,{1},1,0,error) && !sounds.play(1) &&
                  sounds.play(0) && sounds.load(1,8000,{1},1,0,error) && sounds.play(1),
                  "Failed replacement invalidated another slot or prevented retry");
        }
        open(player);
        player.pause(true);
        check(player.trigger(0,Trigger::sustain) && !player.trigger(0,Trigger::sustain),
              "Could not sustain PCM while paused");
        SDL_Delay(80);
        auto stats = player.statistics(0);
        check(stats && stats->started == 1 && stats->sourceFrames == 0, "Paused callback consumed PCM");

        player.pause(false);
        const auto waitFor = [&](auto predicate, const char* message) {
            const auto deadline = SDL_GetTicks() + 1500;
            while (!predicate() && SDL_GetTicks() < deadline) SDL_Delay(5);
            check(predicate(), message);
        };
        waitFor([&] { return player.statistics(0)->wraps != 0; }, "Resumed callback did not consume PCM");
        player.pause(true);
        const auto pausedFrames = player.statistics(0)->sourceFrames;
        SDL_Delay(80);
        check(player.statistics(0)->sourceFrames == pausedFrames, "Second pause did not freeze PCM");
        player.stopAll();
        player.pause(false);
        waitFor([&] { return player.statistics(0)->stopped == 1; }, "Callback did not finish release");

        {
            ChannelPlayer<2> cues({1,0});
            auto bank=samples;
            bank.push_back({{.5f,.5f},1,std::nullopt});
            const std::vector<ChannelCue> start{{0,0},{1,1}};
            check(!cues.cues(start) && !cues.active(0) && cues.open(16000,.75f,bank,error),
                  "Device cue initialization failed");
            cues.pause(true);
            check(cues.cues(start) && cues.active(0) && cues.active(1) && !cues.active(2),
                  "Paused batch not applied");
            cues.pause(false);
            waitFor([&] { return !cues.active(1); },"Short cue did not finish");
            check(cues.active(0) && cues.cues(std::array<int,1>{-1},[](int) {
                return ChannelCue{0,std::nullopt};
            }) && !cues.active(0),"Native stop cue failed");
            check(cues.cues(start) && !cues.open(0,1,bank,error) && !cues.active(0) &&
                  !cues.cues(start) && cues.open(8000,1,bank,error) && cues.cues(start),
                  "Channel replacement or failure recovery failed");
            cues.close();
            check(!cues.active(0) && !cues.cues(start),"Closed channel player retained its bank");
        }

        Player other({1, 0});
        open(other);
        check(player.play(0), "Could not start loop before close");
        player.close();
        player.close();
        check(player.sampleCount() == 0 && player.activeVoices() == 0 &&
              !player.statistics(0) && !player.play(0), "Close retained playback state");
        check(other.play(0), "Close invalidated the second SDL owner");
        open(player);
        check(player.play(0), "Could not start loop before destruction");
    }
    catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
