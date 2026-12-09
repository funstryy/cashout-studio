// The mixer graph, and everything that runs on the audio thread.
//
// Shape: clips read into per-track planar scratch, each track's insert chain
// processes in place, the track is panned and summed into the master, the
// master's own chain runs, and the result is interleaved for the device. One
// pass, no allocation, no locks.
//
// Every change from outside arrives as a command in a ring. The audio thread
// drains the ring at the top of each block, which means a change always lands
// on a block boundary - a gain move can never be half-applied across a
// buffer, and two commands can never interleave.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "audio_buffer.h"
#include "lockfree.h"
#include "sequencer.h"
#include "automation.h"
#include "input_capture.h"

namespace cashout {

// Anything that sits in a track's signal path. Implemented by the VST3
// bridge, and by the built-in processors, so the mixer does not care which
// it is holding.
class InsertProcessor {
public:
    virtual ~InsertProcessor() = default;
    // Planar, in place. Must be real-time safe: no allocation, no locks, no
    // file access. A plugin that breaks that rule is a plugin that clicks.
    virtual void process(float* const* channels, int channelCount, std::uint32_t frames) = 0;
    virtual void reset(double sampleRate, std::uint32_t maxFrames) = 0;
    virtual const char* name() const = 0;
    // Optional control surface. The VST3 bridge leaves these alone; native
    // effects implement them. Called from the command drain, on the audio
    // thread, so they must stay allocation-free.
    virtual void setParameter(int index, float value) { (void) index; (void) value; }
    // Same, but the change belongs `sampleOffset` frames into the block. The
    // default applies it at the block boundary; the VST3 bridge uses the
    // offset for a sample-accurate IParameterChanges point.
    virtual void setParameterAt(int index, float value, int sampleOffset) {
        (void) sampleOffset;
        setParameter(index, value);
    }
    virtual void setBypassed(bool bypassed) { (void) bypassed; }
    // Optional key input for this block, from another track's rendered
    // scratch. Null when the insert has no sidechain assigned.
    virtual void setSidechain(const float* left, const float* right, std::uint32_t frames) {
        (void) left; (void) right; (void) frames;
    }
    // Optional live MIDI. Called on the audio thread from the MIDI drain, so
    // implementations must stay allocation-free. Native effects ignore it.
    virtual void noteOn(int channel, int key, float velocity) { (void) channel; (void) key; (void) velocity; }
    virtual void noteOff(int channel, int key) { (void) channel; (void) key; }
    // A note that starts `sampleOffset` frames into the block and lasts
    // `lengthFrames` (0 = no length). The VST3 bridge places both events.
    virtual void noteOnAt(int channel, int key, float velocity, int sampleOffset, int lengthFrames) {
        (void) sampleOffset; (void) lengthFrames;
        noteOn(channel, key, velocity);
    }
    // A per-note expression value; typeId < 0 means the plugin's first type.
    virtual void noteExpression(int channel, int key, int typeId, double value, int sampleOffset) {
        (void) channel; (void) key; (void) typeId; (void) value; (void) sampleOffset;
    }
    virtual void controlChange(int channel, int controller, float value) {
        (void) channel; (void) controller; (void) value;
    }
};

constexpr int kMaxTracks = 128;
constexpr int kMaxClips = 8192;
constexpr int kMaxInsertsPerTrack = 8;

enum class CommandType : std::uint8_t {
    None,
    SetTrack,        // gain, pan, mute, solo, armed
    AddClip,
    RemoveClip,
    ClearClips,
    SetInsert,       // slot on a track gets a processor (or null to clear)
    Transport,       // play/stop
    Seek,
    SetLoop,
    SetMaster,
    SetTempo,
    RackChannel,     // a channel's instrument: track, instrument, mixerTrack, gain, pan, enabled
    PatternNote,     // track = channel, noteStep, noteKey, gain = velocity, noteLength
    PatternClear,    // track = channel, or -1 for every channel
    PatternConfig,   // track = stepsPerBar, slot = bars, value = swing
    RackTransport,   // flagA = playing
    RackParam,       // track = channel, paramIndex, value
    InsertParameter, // track (-1 master), slot, paramIndex, value
    InsertBypass,    // track (-1 master), slot, flagA
    SetRoute,        // track = source, slot = destination (-1 master), gain, flagA enabled
    SetSend,         // track = source, slot = destination, gain, flagA enabled
    AutoLane,        // automationId, automationKind, track, slot, paramIndex, automationStart, automationLength, flagA loop, flagB enabled
    AutoPoint,       // automationId, automationPosition (0..1), automationValue, automationCurve
    AutoClear,       // every automation lane
    AutoEnable,      // automationId, flagB
    InputMonitor,    // flagA enabled, gain
    InputRecord,     // flagA start/stop
    InputInject,     // buffer: deterministic test/development input
    SetSidechain,    // track, slot, value = source track (-1 clears)
};

// Deliberately trivially copyable and pointer-only: this crosses to the
// audio thread, so it may not own anything that would need destroying there.
struct Command {
    CommandType type{CommandType::None};
    int track{0};
    int slot{0};
    std::int64_t clipId{0};
    const AudioBuffer* buffer{nullptr};
    /** Instrument for RackChannel commands (owned by the engine's control side). */
    Instrument* instrument{nullptr};
    /** Parameter index for RackParam / InsertParameter. */
    int paramIndex{0};
    /** Automation payload (see CommandType::AutoLane / AutoPoint). */
    int automationId{-1};
    int automationKind{0};
    double automationStart{0.0};
    double automationLength{10.0};
    double automationPosition{0.0};
    float automationValue{0.0f};
    int automationCurve{1};
    InsertProcessor* insert{nullptr};
    std::int64_t startFrame{0};
    std::int64_t trimStartFrame{0};
    std::int64_t lengthFrames{0};
    float gain{1.0f};
    float pan{0.0f};
    bool flagA{false};   // mute / playing / loop enabled
    bool flagB{false};   // solo
    bool flagC{false};   // armed
    double value{0.0};
    // Pattern note payload (see CommandType::PatternNote).
    int noteKey{60};
    double noteStep{0.0};
    double noteLength{0.0};
    /** Per-note expression 0..1, or < 0 for none. */
    float expression{-1.0f};
};

struct TrackState {
    float gain{1.0f};
    float pan{0.0f};
    bool mute{false};
    bool solo{false};
    bool armed{false};
    // Routing. A destination must be a later track (or master), which makes
    // the processing order acyclic by construction: tracks render in index
    // order, so a bus always receives its sources before it is processed.
    int routeTrack{-1};      // -1 = master
    float routeGain{1.0f};
    bool routeEnabled{false};
    int sendTrack{-1};       // aux send, -1 = none
    float sendGain{0.0f};
    bool sendEnabled{false};
    InsertProcessor* inserts[kMaxInsertsPerTrack]{};
    // Sidechain source track per insert slot, -1 for none. The source must be
    // an earlier track so its scratch is already rendered this block.
    int sidechainSource[kMaxInsertsPerTrack];
    // Smoothed, because a gain jump inside a block is a click. One-pole
    // toward the target over a few milliseconds is inaudible and costs a
    // multiply-add per block.
    float currentGain{1.0f};
    float currentPan{0.0f};
    // Post-fader peak for the meters, decayed on the audio thread so the UI
    // can poll whenever it likes without missing a transient.
    std::atomic<float> peakL{0.0f};
    std::atomic<float> peakR{0.0f};
};

struct ClipState {
    std::int64_t id{0};
    int track{-1};
    const AudioBuffer* buffer{nullptr};
    std::int64_t startFrame{0};
    std::int64_t trimStartFrame{0};
    std::int64_t lengthFrames{0};
    float gain{1.0f};
    bool active{false};
};

struct MixerSnapshot {
    bool playing{false};
    double positionSeconds{0.0};
    double tempo{120.0};
    bool loopEnabled{false};
    double loopStartSeconds{0.0};
    double loopEndSeconds{0.0};
    int activeClips{0};
    float masterPeakL{0.0f};
    float masterPeakR{0.0f};
    // Pattern playback, which runs on its own loop independently of the song.
    bool rackPlaying{false};
    int rackStep{0};
    int rackTotalSteps{0};
    int rackVoices{0};
    /** The shared automation/recording clock, in seconds. */
    double transportSeconds{0.0};
};

class Mixer : public RackNoteSink {
public:
    Mixer();

    // RackNoteSink: a pattern note from a channel, delivered to the inserts of
    // the track it feeds. Audio thread, from the sequencer's render.
    void rackNoteOn(int track, int channel, int key, float velocity,
                    int sampleOffset, int lengthFrames) override;
    void rackExpression(int track, int channel, int key, float value,
                        int sampleOffset) override;

    // Control thread. Returns false when the ring is full, which only
    // happens if the audio thread has stopped draining it - i.e. the device
    // is closed. The caller reports that rather than spinning.
    bool post(const Command& command);

    // Audio thread. Interleaved output, `channels` wide.
    void render(float* out, std::uint32_t frames, int channels);

    void prepare(double sampleRate, std::uint32_t maxFrames);
    bool prepared() const { return prepared_; }

    // Live MIDI performance, called on the audio thread from the device
    // callback's MIDI drain. They only touch the sequencer's instruments.
    void liveNoteOn(int channel, int key, float velocity) { sequencer_.liveNoteOn(channel, key, velocity); }
    void liveNoteOff(int channel, int key) { sequencer_.liveNoteOff(channel, key); }
    void liveParameter(int channel, int parameter, float value) { sequencer_.liveParameter(channel, parameter, value); }
    void panic() { sequencer_.panic(); }

    // Live MIDI into hosted inserts, on the armed tracks - the same events the
    // sequencer receives, so an armed VST instrument or MIDI effect hears the
    // keyboard. Audio thread; no allocation.
    void liveInsertNoteOn(int channel, int key, float velocity);
    void liveInsertNoteOff(int channel, int key);
    void liveInsertControlChange(int channel, int controller, float value);

    // Input monitoring and recording. The monitor mix is applied on the audio
    // thread; the recorded ring is drained from the control thread after a take.
    void setInputMonitor(bool enabled, float gain) { inputMonitor_ = enabled; inputMonitorGain_ = gain; }
    void setInputRecording(bool recording) { input_.setRecording(recording); }
    /** The ring a capture device feeds (single producer) and the audio thread reads. */
    FloatRing& inputRing() { return input_.input(); }
    void injectInput(const AudioBuffer& buffer);
    /** Drains the recorded take into `out` (interleaved stereo). Returns frames. */
    std::size_t takeRecorded(std::vector<float>& out);
    double inputSampleRate() const { return input_.sampleRate(); }

    MixerSnapshot snapshot() const;
    void trackPeaks(int track, float& left, float& right) const;

    // Always-on capture of the master bus. See retrospective().
    AudioRing& capture() { return capture_; }
    const AudioRing& capture() const { return capture_; }

private:
    void drainCommands();
    void renderClips(std::uint32_t frames, std::int64_t position);
    void applyAutomation(double seconds, std::uint32_t frames);
    /** Delivers one lane value, at a sample offset for parameter targets. */
    void applyLane(const AutomationLane& lane, float value, int sampleOffset);

    SpscQueue<Command, 4096> commands_;

    AutomationState automation_;
    /** Seconds on the project clock. Advanced while anything plays, reset
     *  when a pattern starts or the transport is seeked. Atomic because the
     *  control thread reads it through snapshot(). */
    std::atomic<double> transportSeconds_{0.0};

    InputCapture input_;
    bool inputMonitor_{false};
    float inputMonitorGain_{1.0f};

    TrackState tracks_[kMaxTracks];
    ClipState clips_[kMaxClips];
    InsertProcessor* masterInserts_[kMaxInsertsPerTrack]{};

    // Planar scratch, one pair per track plus the master. Allocated in
    // prepare() and never resized while the device is open.
    std::vector<std::vector<float>> trackScratch_;
    std::vector<float*> scratchPointers_;
    std::vector<float> masterL_;
    std::vector<float> masterR_;

    double sampleRate_{48000.0};
    std::uint32_t maxFrames_{1024};
    bool prepared_{false};
    float gainSmoothing_{0.0f};

    std::atomic<bool> playing_{false};
    std::atomic<std::int64_t> position_{0};
    std::atomic<double> tempo_{120.0};
    std::atomic<bool> loopEnabled_{false};
    std::atomic<std::int64_t> loopStart_{0};
    std::atomic<std::int64_t> loopEnd_{0};
    std::atomic<int> activeClips_{0};
    std::atomic<float> masterGain_{1.0f};
    std::atomic<float> masterPeakL_{0.0f};
    std::atomic<float> masterPeakR_{0.0f};

    AudioRing capture_;

    Sequencer sequencer_;
};

}  // namespace cashout
