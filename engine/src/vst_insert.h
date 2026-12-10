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
    ~VstInsert() override = default;

    // Control thread only. Loads the plugin inside an isolated out-of-process
    // worker so a crashing or hanging plugin cannot take down the audio engine.
    static std::unique_ptr<VstInsert> load(const std::string& path, double sampleRate,
                                           std::uint32_t maxFrames, std::string& error);

    // Control thread / worker only. Loads the plugin directly in the current
    // process (used inside `--vst-worker`).
    static std::unique_ptr<VstInsert> loadInProcess(const std::string& path, double sampleRate,
                                                    std::uint32_t maxFrames, std::string& error);

    // ── parameter discovery (control thread) ──
    virtual int parameterCount() const = 0;
    /** The controller's own count, or -1 when there is no controller. This
     *  separates "the plugin has none" from "the map could not read them". */
    virtual int controllerParameterCount() const = 0;
    /** The result of component->getState() during the state handshake, or
     *  -1 when it was never attempted. */
    virtual int componentStateResult() const = 0;
    /** IUnitInfo counts, or -1 if the plugin has no IUnitInfo / -2 on error.
     *  Program-level data is the other place parameters can hide. */
    virtual int unitCount() const = 0;
    virtual int programListCount() const = 0;
    /** The count from the component cast to IEditController, or -1 if it is
     *  not one. Diagnoses whether the provider's controller is the right
     *  object. */
    virtual int componentParameterCount() const = 0;
    /** Host objects the plugin requested while initializing, and how many
     *  succeeded (host-context instrumentation). */
    virtual int hostRequests() const = 0;
    virtual int hostCreated() const = 0;
    /** The class id (32 hex chars) of the last object the plugin asked the
     *  host to create, empty if it made no request. */
    virtual std::string hostRequestCid() const = 0;
    /** Parameter-delivery counters for the automation investigation: how many
     *  process() calls ran, how many carried parameter changes, and the id of
     *  the last change handed to the processor. */
    virtual int processCalls() const = 0;
    virtual int changeBlocks() const = 0;
    virtual int lastChangeId() const = 0;
    virtual int lastProcessResult() const = 0;
    /** The plugin's state (component + controller) as a hex string, or empty
     *  on failure. What a project saves to reopen the plugin exactly. */
    virtual std::string getState() = 0;
    /** Restores a state produced by getState(). Returns false on bad data. */
    virtual bool setState(const std::string& hex) = 0;
    /** Note-expression types the plugin supports, or -1 without
     *  INoteExpressionController. */
    virtual int expressionCount() const = 0;
    /** One type: id, title, value range. False when the plugin refuses. */
    virtual bool expressionInfo(int index, int& typeId, std::string& title, double& minimum,
                        double& maximum, double& defaultValue) const = 0;

    /** The stable VST3 identity of a parameter, 0-based index. */
    virtual std::uint32_t parameterId(int index) const = 0;
    virtual std::string parameterName(int index) const = 0;
    virtual float parameterValue(int index) const = 0;

    // Samples of delay the plugin introduces. A lookahead compressor or any
    // pitch corrector reports one here, and a mixer that ignores it puts
    // that track late against the rest of the song.
    virtual int latencySamples() const = 0;

    // Sets a parameter from the control thread. The value reaches the
    // processor at the top of the next block, through the SDK's change
    // queues - setting it on the controller alone moves the plugin's own UI
    // and nothing else, which is a mistake this codebase has already made
    // once.
    virtual void setParameter(std::uint32_t id, double normalised) = 0;
    /** Queues a parameter change that the processor receives at
     *  `sampleOffset` inside the next block. */
    virtual void setParameterAt(std::uint32_t id, double normalised, int sampleOffset) = 0;
    /** Reads a parameter's normalized value by stable ParamID (control thread). */
    virtual double parameterValueById(std::uint32_t id) const = 0;
    /** Which module owns the controller's vtable (Windows). Diagnostic for
     *  the ABI investigation: it should be the plugin's own .vst3 module. */
    virtual std::string vtableModule() const = 0;
    /** Which module owns vtable entry `index`, with its offset (Windows). */
    virtual std::string vtableEntry(int index) const = 0;

    // ── Out-of-process sandbox diagnostics & test hooks ──
    virtual bool isSandboxed() const { return false; }
    virtual bool isDead() const { return false; }
    virtual std::uint32_t workerPid() const { return 0; }
    virtual std::string crashError() const { return {}; }
    virtual void crashForTest() {}
};

/** Entry point for `--vst-worker <ipcPrefix> <parentPid>`. */
int runVstSandboxWorker(const std::string& prefix, unsigned long parentPid);

}  // namespace cashout
