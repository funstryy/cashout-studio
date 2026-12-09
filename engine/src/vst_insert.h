// A VST3 plugin running live in a track's signal path.
//
// This is the thing the browser build could never do. In the web studio a
// plugin is *printed*: the audio is shipped to a separate host process,
// rendered offline, and the clip is replaced with the result. That works,
// and it is also not what anybody means by using a plugin - you cannot turn
// a knob and hear it, you cannot A/B a setting, and an amp sim on a vocal
// take is a two-second round trip instead of an effect.
//
// Here the plugin's process() is called from the audio thread, on the same
// buffer the mixer is about to sum, with the same 2.67ms budget as
// everything else in the block.
#pragma once

#include <memory>
#include <string>

#include "mixer.h"

namespace cashout {

class VstInsert : public InsertProcessor {
public:
    ~VstInsert() override;

    // Control thread only. Loading a plugin means loading a DLL, which is
    // about the least real-time-safe thing there is.
    static std::unique_ptr<VstInsert> load(const std::string& path, double sampleRate,
                                           std::uint32_t maxFrames, std::string& error);

    void process(float* const* channels, int channelCount, std::uint32_t frames) override;
    void reset(double sampleRate, std::uint32_t maxFrames) override;
    const char* name() const override;

    // Cashout's automation addresses insert parameters by index; this maps
    // the index onto the plugin's stable VST3 ParamID and delivers the value
    // through the same change queue as setParameter(id, ...).
    void setParameter(int index, float value) override;
    /** Same, positioned `sampleOffset` frames into the block. */
    void setParameterAt(int index, float value, int sampleOffset) override;

    // Live MIDI from the mixer's MIDI drain (audio thread). Notes become VST3
    // events; CCs are mapped through the plugin's IMidiMapping to parameters,
    // which is how VST3 expects MIDI CCs to reach a plugin.
    void noteOn(int channel, int key, float velocity) override;
    void noteOff(int channel, int key) override;
    /** A pattern note: starts at `sampleOffset`, released after `lengthFrames`. */
    void noteOnAt(int channel, int key, float velocity, int sampleOffset, int lengthFrames) override;
    void controlChange(int channel, int controller, float value) override;

    // ── parameter discovery (control thread) ──
    int parameterCount() const;
    /** The controller's own count, or -1 when there is no controller. This
     *  separates "the plugin has none" from "the map could not read them". */
    int controllerParameterCount() const;
    /** The result of component->getState() during the state handshake, or
     *  -1 when it was never attempted. */
    int componentStateResult() const;
    /** IUnitInfo counts, or -1 if the plugin has no IUnitInfo / -2 on error.
     *  Program-level data is the other place parameters can hide. */
    int unitCount() const;
    int programListCount() const;
    /** The count from the component cast to IEditController, or -1 if it is
     *  not one. Diagnoses whether the provider's controller is the right
     *  object. */
    int componentParameterCount() const;
    /** Host objects the plugin requested while initializing, and how many
     *  succeeded (host-context instrumentation). */
    int hostRequests() const;
    int hostCreated() const;
    /** The class id (32 hex chars) of the last object the plugin asked the
     *  host to create, empty if it made no request. */
    std::string hostRequestCid() const;
    /** Parameter-delivery counters for the automation investigation: how many
     *  process() calls ran, how many carried parameter changes, and the id of
     *  the last change handed to the processor. */
    int processCalls() const;
    int changeBlocks() const;
    int lastChangeId() const;
    /** The plugin's state (component + controller) as a hex string, or empty
     *  on failure. What a project saves to reopen the plugin exactly. */
    std::string getState();
    /** Restores a state produced by getState(). Returns false on bad data. */
    bool setState(const std::string& hex);
    /** Note-expression types the plugin supports, or -1 without
     *  INoteExpressionController. */
    int expressionCount() const;
    /** One type: id, title, value range. False when the plugin refuses. */
    bool expressionInfo(int index, int& typeId, std::string& title, double& minimum,
                        double& maximum, double& defaultValue) const;
    /** Queues a per-note expression for the sounding note on `key`. The note
     *  id is resolved on the audio thread when the event is built. */
    void noteExpression(int channel, int key, int typeId, double value, int sampleOffset) override;

    /** The stable VST3 identity of a parameter, 0-based index. */
    std::uint32_t parameterId(int index) const;
    std::string parameterName(int index) const;
    float parameterValue(int index) const;

    // Samples of delay the plugin introduces. A lookahead compressor or any
    // pitch corrector reports one here, and a mixer that ignores it puts
    // that track late against the rest of the song.
    int latencySamples() const;

    // Sets a parameter from the control thread. The value reaches the
    // processor at the top of the next block, through the SDK's change
    // queues - setting it on the controller alone moves the plugin's own UI
    // and nothing else, which is a mistake this codebase has already made
    // once.
    void setParameter(std::uint32_t id, double normalised);
    /** Queues a parameter change that the processor receives at
     *  `sampleOffset` inside the next block. */
    void setParameterAt(std::uint32_t id, double normalised, int sampleOffset);
    /** Reads a parameter's normalized value by stable ParamID (control thread). */
    double parameterValueById(std::uint32_t id) const;
    /** Which module owns the controller's vtable (Windows). Diagnostic for
     *  the ABI investigation: it should be the plugin's own .vst3 module. */
    std::string vtableModule() const;
    /** Which module owns vtable entry `index`, with its offset (Windows). */
    std::string vtableEntry(int index) const;

private:
    VstInsert();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cashout
