# Audio

Vortex provides a platform-independent mixer and an optional SDL3 output layer. Both use the sample and playback types declared in [`vortex/audio/mixer.h`](../include/vortex/audio/mixer.h). The SDL backend is declared in [`vortex/audio/sdl_player.h`](../include/vortex/audio/sdl_player.h).

## Audio data model

`audio::Sample` contains:

| Member | Meaning |
|:--|:--|
| `std::vector<float> pcm` | Decoded **mono floating-point PCM** at the source rate shared by the sample bank |
| `float gain` | Default gain for the sample (default `1.0f`) |
| `std::optional<Loop> loop` | Optional sample-local loop boundaries |

The mixer does not accept compressed files or multiple source rates in one bank. Decode and, where necessary, convert audio before passing it to Vortex. For SDL output, `Player::open(rate, samples, error)` receives that common source rate.

`audio::Loop` holds three frame offsets:

- `firstEnd`: exclusive end of the initial pass, which starts at frame zero;
- `begin`: start of subsequent looping passes;
- `end`: exclusive end of subsequent looping passes.

For example, `Loop{1, 3, 2}` describes an initial pass through frames `0` and `1`, followed by looping passes through frames `1` and `2`. These are frame indices, not milliseconds or byte positions. Applications must supply meaningful boundaries for their sample data.

`audio::MixerConfig` declares the voice count, ramp duration in frames (`rampFrames`, with zero disabling the fade) and a `masterVolume` (default `1.0f`). A mixer owns its sample bank and voice state.

## Standalone mixer example

This code uses the same constructor, sample setup, control and render methods as [`tests/vortex/audio_consumer.cpp`](../tests/vortex/audio_consumer.cpp):

```cpp
#include "vortex/audio/mixer.h"

#include <array>
#include <optional>

int main()
{
    using namespace vortex::audio;

    Mixer mixer({2, 0, 0.5f}); // Two voices; no ramp; half master volume.
    mixer.setSamples({
        {{1.0f, 0.5f, -1.0f}, 0.5f, std::nullopt},
        {{0.0f, 0.5f, 1.0f}, 1.0f, Loop{1, 3, 2}}
    });

    if (!mixer.play(0) || !mixer.play(1)) return 1;

    std::array<float, 6> output{};
    mixer.render(output.data(), output.size());

    const auto first = mixer.statistics(0);
    if (!first || first->completed != 1) return 2;

    mixer.stop(1);
    mixer.render(output.data(), 1);
    return 0;
}
```

`Mixer::render(float* output, std::size_t frames)` writes mono samples to caller-owned storage. The test compares the six output frames against an exact reference sequence and checks playback statistics. The base mixer does not open an audio device or impose a callback model.

### Playback options and controls

| API | Description |
|:--|:--|
| `play(id, options)` | Request playback of a sample ID and return a success flag |
| `trigger(id, mode, active, options)` | Sample a pulse or level and return true only for a new start |
| `stop(id)` | Stop a playing sample ID; ramp handling follows mixer configuration |
| `stopAll()` | Release every voice through its envelope and reset trigger state |
| `clear()` | Clear active playback |
| `setVolume(volume)` | Change master volume |
| `sampleCount()`, `active()`, `playing(id)` | Inspect loaded samples and active playback |
| `statistics(id)` | Optional per-sample `PlaybackStats` |
| `setSamples(samples)` | Replace sample bank, clear voices and reset statistics |

`PlayOptions` controls playback of one request:

- `repeat`: repeat the whole sample when no sample loop is used;
- `useSampleLoop`: use the `Sample::loop` metadata when available (default `true`);
- `restartExisting`: request a restart if that sample is already playing (default `false`);
- `gain`: override the sample's default gain for this voice.

By default, `play()` allows overlapping instances until all voices are occupied. With `restartExisting`, it preferentially reuses the first active voice for that sample. An invalid or empty sample and an exhausted pool can prevent a start.

Use `Mixer::trigger` or `Player::trigger` for repeated requests. The SDL player checks admission and changes playback under one stream lock.

| Mode | Behaviour |
|:--|:--|
| `Trigger::ifIdle` | Accept a pulse only while the sample has no active or releasing voices. |
| `Trigger::oncePerActivation` | Retry a held signal until one start succeeds. Keep the latch after natural completion. A false signal rearms the next episode and leaves the current tail audible. |
| `Trigger::sustain` | Start when the signal is true and the sample is idle. Release the sample on deactivation. Loop boundaries still follow the sample and play options. |

Use a single level policy per sample ID. A suppressed request leaves the statistics unchanged. Explicit stops and bank replacement reset the corresponding latches.

`PlaybackStats` reports `decodedFrames`, `requests`, `started`, `sourceFrames`, `wraps`, `completed` and `stopped`. The mixer test uses these to verify completed one-shots and loop progress. The statistics are measurements of mixer activity, not a wall-clock time source.

A nonzero `rampFrames` enables gradual envelopes. The consumer test also verifies that stopping a looping sample with a five-frame ramp eventually produces silence.

## Sequenced cues and generated tracks

[`ChannelMixer<N>`](../include/vortex/audio/channel_pair.h) owns one immutable bank shared by its independently replaceable channels. `ChannelPair` selects two channels. Use `cues(range)` for a batch of `ChannelCue{channel, sample, options}` or `cues(range, translate)` to map native data in sequence. An empty sample ID stops that channel immediately. An unavailable sample silences its channel. An unknown channel is skipped. Either error yields false after processing the rest of the batch. Rendering combines channels in index order and clamps each addition.

For procedural audio, `MonoTrack(rate, seconds)` allocates a silent mono track. Each `mix(offset, duration, signal)` adds samples in order from a function of local seconds. Offset and duration are truncated separately to whole frames. The track bounds clip each layer. `finish(limit)` applies one final symmetric amplitude limit and transfers the PCM to the caller.

## SDL3 playback

`Vortex::AudioSDL` provides `audio::Player`, which owns a mixer and an SDL3 audio stream. It is available only when the project is configured with SDL3 support.

```cpp
#include "vortex/audio/sdl_player.h"

#include <string>
#include <vector>

int main()
{
    using namespace vortex::audio;

    Player player({2, 8});
    const std::vector<Sample> samples{
        {std::vector<float>(64, 0.25f), 1.0f, Loop{2, 62, 64}}
    };

    std::string error;
    if (!player.open(16000, samples, error)) return 1;

    player.play(0);
    player.pause(true);
    player.pause(false);
    player.stop(0);
    player.close();
    return 0;
}
```

`open()` takes the PCM source rate in Hz, copies/receives the sample bank and writes a failure message to `error` when it cannot open the output. `close()` releases output resources and resets playback state; calling it repeatedly is exercised by the backend test.

`Player` exposes `play`, `trigger`, `stop`, `stopAll`, `setVolume`, `pause`, `sampleCount`, `activeVoices`, `playing` and `statistics`. Pausing freezes playback. The SDL3 dummy-driver test verifies resumption, independent device owners and reopening after close.

`ChannelPlayer<N>::open(rate, gain, samples, error)` connects a channel mixer to an SDL device. A whole batch runs under a single lock, including the optional translator. The translator must avoid re-entering the player. Close or replacement waits for any running callback before releasing the bank.

`QueuedSounds<N>` supports independent one-shot slots with different source rates. `load(index, rate, pcm, gain, rampFrames, error)` prepares the slot and opens its queue. Each `play(index)` replaces the pending audio in that queue. `setGain` updates the common device gain. Failed loads leave that slot unavailable for playback until a successful retry. The other slots keep playing.

For direct PCM submission use `OutputStream::openQueue` followed by `startQueue(pcm, frames, error)`. The queue copies the PCM and starts playback. Failure closes the queue. The lower-level `enqueue`, `replace`, `clearQueue` and `resume` operations remain available.

**Threading contract:** Serialize lifecycle and control calls from your application. The public header states that SDL synchronizes the producer callback with control calls while the device is open. It does not promise that independent concurrent control calls are safe.

## Optional FM synthesis

With `VORTEX_ENABLE_FM=ON`, [FmSynth](../include/vortex/audio/fm.h) in `Vortex::Audio` accepts YM3812 register writes and generates mono float samples. No SDL dependency is needed. The installed package sets `Vortex_HAS_FM` and the target publishes `VORTEX_HAS_FM=1` for feature detection. Default builds leave the option off and never fetch the synthesizer.

```cpp
#include <vortex/audio/fm.h>
#include <array>
#include <stdexcept>

void playNote() {
    vortex::audio::FmSynth chip({0, 1, 50});
    for (unsigned offset : {0u, 3u}) {
        if (!chip.write(0x20 + offset, 1) || !chip.write(0x60 + offset, 0xf0))
            throw std::runtime_error("FM queue full");
    }
    if (!chip.write(0xa0, 0x80) || !chip.write(0xb0, 0x31))
        throw std::runtime_error("FM queue full");
    std::array<float, 1024> output{};
    chip.render(output.data(), output.size());
}
```

- Construct on the control thread. The instance owns the chip, a 256-entry FIFO, phase and converter history. Serialize control and rendering externally. A failed reset leaves the previous state usable. A successful reset discards the queue and restores cold chip state.
- `write` accepts an eight-bit address and value. Failure leaves the full queue intact. The first idle write takes effect at the next sample. A zero interval applies the complete burst in order. With a nonzero `writeSpacingUs` each subsequent write is due on the first frame reaching its deadline. Fractional time is retained within the burst.
- `render` borrows a writable buffer of the requested frame count, a context and two optional nonthrowing callbacks. For an event frequency of `numerator / divisor` Hz the tick count after N frames is `floor(N × numerator / (49716 × divisor))`. The tick runs after the completed interval and can enqueue writes for the next sample. Zero numerator disables the clock. Divisor must be positive with `49716 × divisor` representable as unsigned. Frequencies above the output rate are rejected.
- The PCM callback supplies one normalized mono float per source frame at `pcmRate`. Zero disables it. Equal rates pass through directly. Lower rates use causal linear interpolation with a one-source-frame delay and persistent remainder. This input does not downsample. Both gains must be finite. Choose headroom before the final saturating sum. The output rate is 49,716 Hz, the nearest integer to the nominal 3,579,545 Hz chip clock divided by 72.
- For real-time use connect the producer of one AudioSDL `OutputStream` at `FmSynth::sampleRate`. Use `withLock` for controls outside the callback. Keep the context alive until close returns. The backend performs the final device conversion. The chip never reads a score or chooses a program, pitch, volume or loop.

[Independent tests](../tests/vortex/fm.cpp) cover timing, queue exhaustion and recovery, conversion, invalid configuration, reset and split buffers. The [external room audio case](../examples/room/cases.cpp) uses the installed API with synthetic events. Run `ctest --test-dir build/fm -R 'vortex_fm|vortex_installed_room'` after building the full configuration.

### OPN2 register input

The same option publishes VORTEX_HAS_OPN2=1. Use [Opn2](../include/vortex/audio/opn2.h) on a single serialized thread. Supply a positive chip clock to sampleRate, issue ordered writes on banks 0 and 1, and render the desired intervals as mono floats. The chip models a small constant DAC offset. The caller owns event timing. Timers, status reads and bus contention are outside this interface. The [standalone test](../tests/vortex/opn2.cpp) checks both banks, reset and split buffers.

### Dependency and redistribution

The only optional FM dependency is [ymfm at 7c14828549bcfc0fde5347aa32518eb25386d68b](https://github.com/aaronsgiles/ymfm/tree/7c14828549bcfc0fde5347aa32518eb25386d68b). [CMake](../src/vortex/CMakeLists.txt) verifies the archive SHA-256 `d7d4d005bbf0b26ee00eae20609db08b5775e9071e1f47e79e1f1d0d53e10460`. The OPL and OPN units and their ADPCM and PCM link dependencies compile directly into the static Audio archive. No third-party headers or libraries are required by the installed client. For offline builds use `FETCHCONTENT_SOURCE_DIR_YMFM` with that verified checkout. Preserve the [BSD-3-Clause notice](../licenses/ymfm.txt) with binary distributions. FM installations include it in the package data directory under `Vortex/licenses/ymfm.txt`.

## Responsibilities outside Vortex

A DOS sample bank or another proprietary file format needs an application-side decoder. Game rules also decide which cue to play, whether it loops and what volume to request. In Extremis RE these rules and file decoders remain part of the game; they are not part of Vortex's public audio API.

**Source of truth:** [`tests/vortex/audio_consumer.cpp`](../tests/vortex/audio_consumer.cpp) and [`tests/vortex/audio_sdl.cpp`](../tests/vortex/audio_sdl.cpp).

## Fixed-clock noise

`Vortex::Audio` publishes `VORTEX_HAS_SN76489=1`. Its portable
[Sn76489Noise](../include/vortex/audio/sn76489.h) implements the integrated
16-bit shift register with feedback from bits 0 and 3 for white noise or bit
0 for periodic noise. The initial register is 0x8000. Steps occur on rising
edges at the input clock divided by 512, 1024 or 2048. A new control latch
resets the register while the frequency divider finishes its current half
period. Muting preserves the phase. The synthesis covers the fixed rates.
Tone channels, tone-clocked noise and analog filtering are outside its scope.

Use one instance per source, serialize calls, send noise and volume latch
bytes and render a borrowed float buffer at `Sn76489Noise::sampleRate(clockHz)`.
See the [independent C++17 client](../tests/vortex/sn76489.cpp) for mode,
phase, gain and reset checks. The host chooses the command sequence and gain.
For an SDL stream issue control calls under `OutputStream::withLock` and
stop the callback before releasing the instance.

## Block and event scheduling

[BlockStream and renderTimed](../include/vortex/audio/block_stream.h) adapt mono producers to device callback sizes. Keep one block stream per producer. Refill the next slot synchronously, returning true to quantize freshly written samples or false without writing to retain the slot's previous samples. Gain applies while copying to output. Call `clear(false)` to silence and restart a block without rewinding slot rotation. Serialize resets with rendering.

For a clocked producer, retain the unsigned phase across calls. Supply a positive period, a phase below the period and a rate below the period. Zero rate suspends event advances. Each tick can change the next rate. The producer receives contiguous runs ending exactly at tick boundaries. Validate the clock before entering a device callback and avoid throwing, blocking or allocating in callbacks. See [boundary cases](../tests/vortex/block_stream.cpp) and the installed room audio test.
