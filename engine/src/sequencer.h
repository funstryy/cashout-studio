// Pattern sequencing and instrument voices, on the audio thread.
//
// The sequencer is the native answer to "what plays, and exactly when".
// It keeps a pattern of notes per channel, a fixed pool of sampler voices,
// and a position measured in steps rather than frames - so a tempo change
// moves the grid underneath the notes instead of detuning the pattern.
//
// Everything here is real-time safe by construction:
//   - fixed arrays, no allocation after startup;
//   - the pattern is edited only on the audio thread, by commands drained
//     from the mixer's lock-free ring;
//   - voices are a fixed pool, stolen rather than grown;
//   - no locks and no I/O.
//
// It is a foundation: sampler instruments, step timing, swing, looping and
// voice release. A synth registry, effects and automation build on the same
// note events.
#pragma once

#include <atomic>
#include <cstdint>

#include "audio_buffer.h"

namespace cashout {

constexpr int kMaxPatternNotes = 8192;
constexpr int kMaxVoices = 256;
constexpr int kMaxRackChannels = 128;

struct RackChannelState {
    const AudioBuffer* buffer{nullptr};
    float gain{1.0f};
    float pan{0.0f};
    int mixerTrack{-1};
    bool enabled{true};
};

struct PatternNote {
    int channel{0};
    /** Grid position, in steps. */
    double step{0.0};
    int key{60};
    float velocity{1.0f};
    /** Length in steps; 0 = let the sample ring out. */
    double lengthSteps{0.0};
};

class Sequencer {
public:
    void prepare(double sampleRate);

    // ── control path (applied by the mixer's command drain) ──
    void setChannel(int index, const AudioBuffer* buffer, float gain, float pan, int mixerTrack, bool enabled);
    void addNote(int channel, double step, int key, float velocity, double lengthSteps);
    void clearPattern(int channel); // -1 = every channel
    void configure(int stepsPerBar, int bars, double swing);
    void setPlaying(bool playing);

    // ── audio thread ──
    // Renders this block's note onsets and voices into the per-track scratch
    // (two planes per track), then advances the pattern clock.
    void render(std::uint32_t frames, float* const* scratch, double tempo);

    bool playing() const { return playing_.load(std::memory_order_acquire); }
    int currentStep() const { return currentStep_.load(std::memory_order_relaxed); }
    int totalSteps() const { return totalSteps_; }
    int activeVoices() const { return voicesActive_; }
    /** Tracks that may receive instrument output, so the mixer clears and
     *  sums them even when no clip or insert touches them. */
    const bool* usedTracks() const { return usedTrack_; }

private:
    struct Voice {
        const AudioBuffer* buffer{nullptr};
        double position{0.0};   // in source frames
        double rate{1.0};
        float gainL{1.0f};
        float gainR{1.0f};
        int track{-1};
        std::int64_t remaining{-1}; // output frames; -1 = until the sample ends
        std::uint32_t startOffset{0};
        bool active{false};
    };

    void trigger(const PatternNote& note, std::uint32_t offset, double stepFrames);
    void renderVoices(std::uint32_t frames, float* const* scratch);

    RackChannelState channels_[kMaxRackChannels];
    bool usedTrack_[kMaxRackChannels]{};
    PatternNote notes_[kMaxPatternNotes];
    int noteCount_{0};
    Voice voices_[kMaxVoices];
    int voiceCursor_{0};

    int stepsPerBar_{16};
    int bars_{1};
    int totalSteps_{16};
    double swing_{0.0};

    double positionSteps_{0.0};
    double sampleRate_{48000.0};

    std::atomic<bool> playing_{false};
    std::atomic<int> currentStep_{0};
    int voicesActive_{0};
};

} // namespace cashout
