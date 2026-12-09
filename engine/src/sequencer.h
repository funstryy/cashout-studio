// Pattern sequencing, on the audio thread.
//
// The sequencer owns when: a pattern of notes per channel, a position in
// steps, swing, looping. It does not own sound: each channel holds an
// Instrument (instrument.h), handed over by the control thread, and the
// sequencer only triggers it and asks it to render.
//
// Real-time safety: fixed arrays, no allocation, no locks, no I/O. The
// pattern is edited only on the audio thread by commands drained from the
// mixer's lock-free ring; instruments are configured through the same drain.
#pragma once

#include <atomic>
#include <cstdint>

#include "instrument.h"

namespace cashout {

constexpr int kMaxPatternNotes = 8192;
constexpr int kMaxRackChannels = 128;

struct RackChannelState {
    Instrument* instrument{nullptr};
    float gain{1.0f};
    float pan{0.0f};
    int mixerTrack{-1};
    bool enabled{true};
};

// Receives the pattern notes a channel plays, for hosted inserts. The mixer
// implements it: it owns the insert chains of the tracks the channels feed.
class RackNoteSink {
public:
    virtual ~RackNoteSink() = default;
    virtual void rackNoteOn(int track, int channel, int key, float velocity,
                            int sampleOffset, int lengthFrames) = 0;
    /** A per-note expression value (0..1) for the note that just started. */
    virtual void rackExpression(int track, int channel, int key, float value,
                                int sampleOffset) = 0;
};

struct PatternNote {
    int channel{0};
    /** Grid position, in steps. */
    double step{0.0};
    int key{60};
    float velocity{1.0f};
    /** Length in steps; 0 = let the instrument decide (a one-shot). */
    double lengthSteps{0.0};
    /** Per-note expression 0..1, or < 0 for none. */
    float expression{-1.0f};
};

class Sequencer {
public:
    void prepare(double sampleRate);

    // ── control path (applied by the mixer's command drain) ──
    void setChannel(int index, Instrument* instrument, float gain, float pan, int mixerTrack, bool enabled);
    void setChannelParameter(int index, int parameter, float value);
    void addNote(int channel, double step, int key, float velocity, double lengthSteps,
                 float expression = -1.0f);
    void clearPattern(int channel); // -1 = every channel
    void configure(int stepsPerBar, int bars, double swing);
    void setPlaying(bool playing);

    // ── live performance (audio thread: called while draining MIDI) ──
    void liveNoteOn(int channel, int key, float velocity);
    void liveNoteOff(int channel, int key);
    void liveParameter(int channel, int parameter, float value);
    void panic();

    // ── audio thread ──
    void render(std::uint32_t frames, float* const* scratch, double tempo,
                RackNoteSink* sink = nullptr);

    bool playing() const { return playing_.load(std::memory_order_acquire); }
    int currentStep() const { return currentStep_.load(std::memory_order_relaxed); }
    int totalSteps() const { return totalSteps_; }
    int activeVoices() const { return voicesActive_.load(std::memory_order_relaxed); }
    /** Tracks that may receive instrument output, so the mixer clears and
     *  sums them even when no clip or insert touches them. */
    const bool* usedTracks() const { return usedTrack_; }

private:
    void trigger(const PatternNote& note, std::uint32_t offset, double stepFrames);

    RackChannelState channels_[kMaxRackChannels];
    bool usedTrack_[kMaxRackChannels]{};
    PatternNote notes_[kMaxPatternNotes];
    int noteCount_{0};

    RackNoteSink* sink_{nullptr};
    int stepsPerBar_{16};
    int bars_{1};
    int totalSteps_{16};
    double swing_{0.0};

    double positionSteps_{0.0};
    double sampleRate_{48000.0};

    std::atomic<bool> playing_{false};
    std::atomic<int> currentStep_{0};
    std::atomic<int> voicesActive_{0};
};

} // namespace cashout
