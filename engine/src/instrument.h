// Instruments: the thing a pattern note actually plays.
//
// One interface for the sampler and the synthesizer, so the sequencer never
// grows a switch statement every time an instrument is added. Instruments are
// created on the control thread (the registry), handed to the audio thread as
// raw pointers through the mixer's command ring, and never destroyed there -
// the same lifetime rule the VST3 inserts already follow.
//
// Audio-thread rules, as everywhere in this engine: fixed voice pools, no
// allocation, no locks, no I/O. Parameters are plain fields written by the
// command drain and read by the render loop.
#pragma once

#include <cstdint>
#include <string>

#include "audio_buffer.h"

namespace cashout {

enum class InstrumentKind : int {
    Sampler = 0,
    Synth = 1,
};

// Parameter indices shared by the command surface and the serialized state.
enum InstrumentParam : int {
    ParamWaveform = 0,   // 0 sine, 1 triangle, 2 saw, 3 square
    ParamOctave = 1,
    ParamDetune = 2,     // cents, spread between the two oscillators
    ParamAttack = 3,     // seconds
    ParamDecay = 4,
    ParamSustain = 5,    // 0..1
    ParamRelease = 6,
    ParamCutoff = 7,     // Hz
    ParamResonance = 8,  // 0..1
    ParamFilterType = 9, // 0 low-pass, 1 high-pass, 2 band-pass
    ParamGain = 10,
    ParamPitch = 11,     // sampler: semitones
    ParamPitchBend = 12, // -1..1, ±2 semitones on the synth
    ParamModulation = 13, // 0..1, opens the synth filter
    ParamCount = 14,
};

// Everything an instrument needs to be rebuilt from a project. Plain data, so
// it can be written by the frontend's project JSON and read back without
// depending on any live engine object.
struct InstrumentState {
    InstrumentKind kind{InstrumentKind::Sampler};
    int waveform{2};
    int octave{0};
    float detuneCents{8.0f};
    float attack{0.005f};
    float decay{0.12f};
    float sustain{0.7f};
    float release{0.18f};
    float cutoff{4000.0f};
    float resonance{0.7f};
    int filterType{0};
    float gain{0.7f};
    float pitchSemitones{0.0f};
};

class Instrument {
public:
    virtual ~Instrument() = default;

    virtual void prepare(double sampleRate) = 0;
    // `offset` is the sample within the current block where the note starts,
    // so the sequencer keeps sample-accurate timing. `lengthFrames` 0 means
    // the note is held until noteOff (or the sample ends).
    virtual void noteOn(int key, float velocity, std::int64_t lengthFrames, std::uint32_t offset) = 0;
    virtual void noteOff(int key) = 0;
    virtual void allNotesOff() = 0;

    // Adds this instrument's output into the track's stereo scratch. The
    // channel's gain and pan are applied here, per voice, so a rack channel's
    // fader still means what it did with the old sampler.
    virtual void render(float* left, float* right, std::uint32_t frames, float gainL, float gainR) = 0;

    virtual void setParameter(int index, float value) = 0;
    virtual void applyState(const InstrumentState& state) = 0;
    virtual InstrumentState state() const = 0;

    virtual int activeVoices() const = 0;
    virtual InstrumentKind kind() const = 0;
    virtual const char* name() const = 0;
    virtual void reset() = 0;
};

// ── registry (control thread only) ──
struct InstrumentDescriptor {
    InstrumentKind kind;
    const char* id;
    const char* name;
};
const InstrumentDescriptor* instrumentCatalog(int& count);

// Creates an instrument. `sample` is kept by pointer and must outlive it (the
// engine's loaded-buffer pool does); it may be null for the synth.
Instrument* createInstrument(InstrumentKind kind, const AudioBuffer* sample);

// Rebuilds an instrument from a saved state.
Instrument* createInstrumentFromState(const InstrumentState& state, const AudioBuffer* sample);

// Text form for project storage: "kind=synth;waveform=2;cutoff=4000;..."
std::string serializeInstrumentState(const InstrumentState& state);
bool parseInstrumentState(const std::string& text, InstrumentState& state);

} // namespace cashout
