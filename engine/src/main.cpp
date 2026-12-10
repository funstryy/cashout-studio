// Cashout Studio audio engine.
//
// A separate process from the UI, on purpose. The studio's front end is a
// web view, and a web view is a thing that stops the world to do layout; an
// audio thread living in the same process as that is an audio thread that
// glitches whenever somebody opens a panel. Out here the render loop is on
// an MMCSS Pro Audio thread with nothing else in the address space that can
// block it, and the UI drives it over a loopback socket - a few dozen bytes
// per gesture, nowhere near the audio path.
//
// The protocol is newline-delimited JSON, one object per line, one reply per
// command. Loopback only, and deliberately not part of the collaboration
// surface: this speaks to the studio's own backend on the same machine and
// nothing else should ever reach it.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <objbase.h>

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "device.h"
#include "json.h"
#include "flp_import.h"
#include "instrument.h"
#include "effects.h"
#include "midi_input.h"
#include "input_device.h"
#include "dsp.h"
#include "mastering.h"
#include "mixer.h"
#include "wav.h"

#if CASHOUT_ENGINE_VST3
#include "vst_insert.h"
#endif

#pragma comment(lib, "ws2_32.lib")

namespace cashout {
namespace {

#if CASHOUT_ENGINE_VST3
// A plugin is foreign native code. An exception thrown inside it cannot be
// caught by a C++ catch(...) here: an MSVC-built plugin uses a different EH
// model from this MinGW build, and the unwind terminates the process. SEH
// sits below both, so the boundary is guarded there: a structured exception
// costs the plugin load, not the session.
VstInsert* loadInsertRaw (const std::string& path, double rate, std::uint32_t frames,
                          std::string& error) {
    return VstInsert::load (path, rate, frames, error).release ();
}

// Kept free of local objects on purpose: a function that needs C++ unwinding
// cannot contain __try. If the plugin raises, the guarded frame is abandoned
// (the half-built insert leaks) and the engine keeps its address space.
VstInsert* loadInsertGuarded (const std::string& path, double rate, std::uint32_t frames,
                              std::string& error) {
#if defined(_MSC_VER) || defined(__clang__)
    __try {
        return loadInsertRaw (path, rate, frames, error);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        error = "the plugin raised a structured exception while loading";
        return nullptr;
    }
#else
    return loadInsertRaw (path, rate, frames, error);
#endif
}
#endif

constexpr int kDefaultPort = 9310;

class Engine {
public:
    std::string handle(const std::string& line);

private:
    std::string reply(bool ok, const std::string& message = {}) {
        json::Writer w;
        w.openObject().field("ok", ok);
        if (!message.empty()) w.field("error", message);
        w.closeObject();
        return w.str();
    }

    std::string describeStatus();
    std::string commitCapture(const json::Object& request);
    /** Drains native MIDI into the sequencer. Audio thread; no allocation. */
    void drainMidi();

    // One recorded note, queued by the audio thread for the control side.
    struct RecordedNote {
        int key{60};
        double start{0.0};
        double length{0.0};
        float velocity{1.0f};
    };
    struct PendingNote {
        bool active{false};
        double start{0.0};
        float velocity{1.0f};
    };

    // Everything the audio thread is allowed to read lives here, owned by
    // this thread and never mutated once published.
    std::map<std::string, AudioBufferPtr> originals_;
    std::map<std::string, AudioBufferPtr> prepared_;
    // Instruments and native effects outlive a channel or slot being cleared:
    // the audio thread may still be reading one when the command that detaches
    // it is drained, so the control side keeps them until the engine exits.
    std::vector<std::unique_ptr<Instrument>> instruments_;
    std::vector<std::unique_ptr<InsertProcessor>> nativeInserts_;
#if CASHOUT_ENGINE_VST3
    std::vector<std::unique_ptr<VstInsert>> inserts_;
    /** Which VST3 insert is in a mixer slot, so parameters can be addressed. */
    std::map<std::pair<int, int>, VstInsert*> vstSlots_;
#endif

    AudioDevice device_;
    AudioInputDevice inputDevice_;
    Mixer mixer_;
    std::int64_t nextClipId_{1};

    // Native MIDI: the driver pushes into midi_, the audio thread drains it.
    MidiInput midi_;
    std::atomic<int> midiChannel_{0};
    std::atomic<bool> midiMonitor_{true};
    std::atomic<bool> midiRecord_{false};
    std::atomic<bool> midiPanic_{false};
    // Audio-thread-owned recording state.
    PendingNote pending_[128];
    bool sustainDown_{false};
    bool sustained_[128]{};
    // Audio thread produces, the control thread consumes in midiTake.
    SpscQueue<RecordedNote, 1024> recordedMidi_;
};

void writeAnalysis(json::Writer& w, const char* key, const Analysis& analysis) {
    w.key(key).openObject()
        .field("lufs", analysis.loudness.integratedLufs)
        .field("shortTermMaxLufs", analysis.loudness.shortTermMaxLufs)
        .field("lra", analysis.loudness.loudnessRange)
        .field("truePeakDb", analysis.loudness.truePeakDb)
        .field("samplePeakDb", analysis.loudness.samplePeakDb)
        .field("crestDb", analysis.loudness.crestDb)
        .field("correlation", analysis.spectrum.correlation)
        .field("width", analysis.spectrum.widthRatio)
        .field("seconds", analysis.durationSeconds)
        .openArray("bands");
    for (int b = 0; b < dsp::SpectralProfile::kBands; ++b) {
        w.openObject().field("hz", analysis.spectrum.centres[b])
            .field("db", analysis.spectrum.bandDb[b]).closeObject();
    }
    w.closeArray().closeObject();
}

void writePlan(json::Writer& w, const MasteringPlan& plan) {
    w.key("plan").openObject()
        .field("highPassHz", plan.highPassHz)
        .field("compressorRatio", plan.compressorRatio)
        .field("compressorThresholdDb", plan.compressorThresholdDb)
        .field("widthScale", plan.widthScale)
        .field("preGainDb", plan.preGainDb)
        .field("ceilingDb", plan.limiterCeilingDb)
        .field("gainReductionDb", plan.estimatedGainReductionDb)
        .field("loudnessMissLu", plan.loudnessMissLu)
        .openArray("eq");
    for (const auto& move : plan.eq) {
        w.openObject().field("hz", move.hz).field("db", move.gainDb).closeObject();
    }
    w.closeArray().closeObject();
}

void writeHarmony(json::Writer& w, const dsp::HarmonyResult& harmony) {
    w.key("harmony").openObject()
        .field("key", harmony.keyRoot >= 0
                          ? std::string(dsp::noteName(harmony.keyRoot)) +
                                (harmony.keyMinor ? " minor" : " major")
                          : std::string("unclear"))
        .field("keyRoot", harmony.keyRoot)
        .field("minor", harmony.keyMinor)
        .field("confidence", harmony.keyConfidence)
        .field("movement", harmony.harmonicMovement)
        .openArray("chords");
    for (const auto& span : harmony.chords) {
        w.openObject()
            .field("name", span.root >= 0
                               ? std::string(dsp::noteName(span.root)) +
                                     (span.minorQuality ? "m" : "")
                               : std::string("-"))
            .field("root", span.root)
            .field("minor", span.minorQuality)
            .field("start", span.startSeconds)
            .field("seconds", span.seconds)
            .field("confidence", span.confidence)
            .closeObject();
    }
    w.closeArray().closeObject();
}

std::string Engine::describeStatus() {
    const auto status = device_.status();
    const auto snap = mixer_.snapshot();

    json::Writer w;
    w.openObject()
        .field("ok", true)
        .field("open", status.open)
        .field("device", status.deviceName)
        .field("exclusive", status.exclusive)
        .field("sampleRate", static_cast<long long>(status.sampleRate))
        .field("bufferFrames", static_cast<long long>(status.bufferFrames))
        .field("channels", status.channels)
        .field("latencyMs", status.outputLatencyMs)
        .field("framesRendered", static_cast<long long>(status.framesRendered))
        .field("xruns", static_cast<long long>(status.xruns))
        .field("loadPeak", status.loadPeak)
        .field("loadRecent", status.loadRecent)
        .field("playing", snap.playing)
        .field("position", snap.positionSeconds)
        .field("tempo", snap.tempo)
        .field("clips", snap.activeClips)
        .field("rackPlaying", snap.rackPlaying)
        .field("rackStep", static_cast<long long>(snap.rackStep))
        .field("rackSteps", static_cast<long long>(snap.rackTotalSteps))
        .field("voices", static_cast<long long>(snap.rackVoices))
        .field("peakL", static_cast<double>(snap.masterPeakL))
        .field("peakR", static_cast<double>(snap.masterPeakR))
        .field("captureSeconds",
               status.sampleRate > 0
                   ? static_cast<double>(mixer_.capture().capacityFrames()) / status.sampleRate
                   : 0.0)
        .closeObject();
    return w.str();
}

// Retrospective capture.
//
// The engine has been holding the last thirty seconds of the master bus in
// a ring since the device opened, because it costs one memcpy per block to
// do so and nothing to leave running. This is what turns "that take was
// perfect and I wasn't recording" into a file - the take already exists, it
// just has not been written down yet. No DAW I know of offers this for
// audio; a few do it for MIDI, which is the easy half.
std::string Engine::commitCapture(const json::Object& request) {
    const auto status = device_.status();
    if (!status.open) return reply(false, "the device is not open");

    auto pathIt = request.find("path");
    if (pathIt == request.end()) return reply(false, "capture needs a path");

    double seconds = 30.0;
    auto secondsIt = request.find("seconds");
    if (secondsIt != request.end()) seconds = secondsIt->second.asNumber();

    auto& ring = mixer_.capture();
    const std::size_t wanted = (std::min)(ring.capacityFrames(),
                                          static_cast<std::size_t>(seconds * status.sampleRate));
    if (wanted == 0) return reply(false, "nothing captured yet");

    std::vector<float> audio(wanted * 2, 0.0f);
    ring.readLatest(audio.data(), wanted);

    std::string error;
    if (!writeWavFile(pathIt->second.asString(), audio.data(), wanted, 2, status.sampleRate,
                      error)) {
        return reply(false, error);
    }

    json::Writer w;
    w.openObject()
        .field("ok", true)
        .field("path", pathIt->second.asString())
        .field("seconds", static_cast<double>(wanted) / status.sampleRate)
        .closeObject();
    return w.str();
}

void Engine::drainMidi() {
    const double now = mixer_.snapshot().transportSeconds;
    const int channel = midiChannel_.load(std::memory_order_relaxed);
    const bool monitor = midiMonitor_.load(std::memory_order_relaxed);
    const bool record = midiRecord_.load(std::memory_order_relaxed);

    auto closePending = [&](int key) {
        auto& pending = pending_[key & 127];
        if (!pending.active) return;
        if (record) {
            RecordedNote recorded;
            recorded.key = key;
            recorded.start = pending.start;
            recorded.length = (std::max)(0.01, now - pending.start);
            recorded.velocity = pending.velocity;
            recordedMidi_.push(recorded);
        }
        pending.active = false;
    };

    auto panic = [&]() {
        for (int key = 0; key < 128; ++key) {
            closePending(key);
            sustained_[key] = false;
        }
        sustainDown_ = false;
        mixer_.panic();
    };

    if (midiPanic_.exchange(false, std::memory_order_relaxed)) panic();

    RawMidi raw;
    while (midi_.pop(raw)) {
        if (raw.status == 0xFF) { // the device disappeared
            panic();
            continue;
        }
        MidiEvent event;
        if (!parseMidi(raw, event)) continue;
        switch (event.type) {
            case MidiEvent::NoteOn:
                if (monitor) mixer_.liveNoteOn(channel, event.note, event.value);
                mixer_.liveInsertNoteOn(channel, event.note, event.value);
                if (record) {
                    closePending(event.note); // a repeat before the note-off
                    auto& pending = pending_[event.note & 127];
                    pending.active = true;
                    pending.start = now;
                    pending.velocity = event.value;
                }
                break;
            case MidiEvent::NoteOff:
                // Hosted plugins get the note off immediately; the pedal is
                // forwarded as CC64 and they do their own sustaining.
                mixer_.liveInsertNoteOff(channel, event.note);
                if (sustainDown_) {
                    sustained_[event.note & 127] = true;
                } else {
                    if (monitor) mixer_.liveNoteOff(channel, event.note);
                    closePending(event.note);
                }
                break;
            case MidiEvent::ControlChange:
                mixer_.liveInsertControlChange(channel, event.controller, event.value);
                if (event.controller == 64) { // sustain pedal
                    const bool down = event.value >= 0.5f;
                    if (sustainDown_ && !down) {
                        for (int key = 0; key < 128; ++key) {
                            if (!sustained_[key]) continue;
                            if (monitor) mixer_.liveNoteOff(channel, key);
                            closePending(key);
                            sustained_[key] = false;
                        }
                    }
                    sustainDown_ = down;
                } else if (event.controller == 1 && monitor) { // modulation wheel
                    mixer_.liveParameter(channel, ParamModulation, event.value);
                }
                break;
            case MidiEvent::PitchBend:
                if (monitor) mixer_.liveParameter(channel, ParamPitchBend, event.value);
                // VST3 numbers pitch bend 129; its value is normalised 0..1.
                mixer_.liveInsertControlChange(channel, 129, (event.value + 1.0f) * 0.5f);
                break;
            case MidiEvent::Aftertouch:
                mixer_.liveInsertControlChange(channel, 128, event.value);
                break;
            default:
                break;
        }
    }
}

std::string Engine::handle(const std::string& line) {
    json::Object request;
    if (!json::parseObject(line, request)) return reply(false, "not a JSON object");

    auto commandIt = request.find("cmd");
    if (commandIt == request.end()) return reply(false, "no cmd");
    const std::string cmd = commandIt->second.asString();

    auto number = [&](const char* key, double fallback) {
        auto it = request.find(key);
        return it == request.end() ? fallback : it->second.asNumber();
    };
    auto integer = [&](const char* key, long long fallback) {
        auto it = request.find(key);
        return it == request.end() ? fallback : it->second.asInt();
    };
    auto flag = [&](const char* key, bool fallback) {
        auto it = request.find(key);
        return it == request.end() ? fallback : it->second.asBool();
    };
    auto text = [&](const char* key) {
        auto it = request.find(key);
        return it == request.end() ? std::string() : it->second.asString();
    };
    auto frames = [&](double seconds) {
        const auto rate = device_.status().sampleRate;
        return static_cast<std::int64_t>(seconds * (rate > 0 ? rate : 48000));
    };

    if (cmd == "ping") return reply(true);

    if (cmd == "importFlp") {
        // Reads an FL Studio project through the reused LYNX reader and writes
        // a neutral JSON description. No audio device is needed, so this works
        // even when the engine is running headless.
        const std::string path = text("path");
        const std::string out = text("out");
        if (path.empty() || out.empty()) return reply(false, "importFlp needs path and out");

        char error[512] = {0};
        if (cashout_flp_export_json(path.c_str(), out.c_str(), error, sizeof error) != 0)
            return reply(false, error[0] ? error : "could not read the FL Studio project");

        json::Writer w;
        w.openObject().field("ok", true).field("out", out).closeObject();
        return w.str();
    }

    if (cmd == "devices") {
        json::Writer w;
        w.openObject().field("ok", true).openArray("devices");
        for (const auto& info : enumerateOutputDevices()) {
            w.openObject()
                .field("id", info.id)
                .field("name", info.name)
                .field("default", info.isDefault)
                .field("mixRate", static_cast<long long>(info.mixRate))
                .field("channels", info.mixChannels)
                .closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "open") {
        DeviceConfig config;
        config.deviceId = text("device");
        config.sampleRate = static_cast<std::uint32_t>(integer("sampleRate", 48000));
        config.bufferFrames = static_cast<std::uint32_t>(integer("bufferFrames", 256));
        config.exclusive = flag("exclusive", false);

        std::string error;
        if (!device_.open(config, [this](float* out, std::uint32_t f, int c) {
                drainMidi();
                mixer_.render(out, f, c);
            }, error)) {
            return reply(false, error);
        }

        const auto status = device_.status();
        mixer_.prepare(status.sampleRate, status.bufferFrames);

        // Everything already loaded has to be brought to the new rate, or a
        // project opened before the device was chosen plays back at the
        // wrong pitch.
        prepared_.clear();
        for (const auto& entry : originals_) {
            prepared_[entry.first] = resampleTo(entry.second, status.sampleRate);
        }
        return describeStatus();
    }

    if (cmd == "close") {
        device_.close();
        return reply(true);
    }

    if (cmd == "status") return describeStatus();

    if (cmd == "load") {
        const std::string id = text("id");
        const std::string path = text("path");
        if (id.empty() || path.empty()) return reply(false, "load needs id and path");

        std::string error;
        auto buffer = readWavFile(path, error);
        if (!buffer) return reply(false, error);

        originals_[id] = buffer;
        const auto rate = device_.status().sampleRate;
        prepared_[id] = rate > 0 ? resampleTo(buffer, rate) : buffer;

        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("id", id)
            .field("seconds", prepared_[id]->seconds())
            .field("channels", prepared_[id]->channelCount())
            .field("sourceRate", static_cast<long long>(buffer->sampleRate))
            .closeObject();
        return w.str();
    }

    if (cmd == "unload") {
        // Only safe with the clips gone first, which the caller is expected
        // to have done - the mixer holds raw pointers into these.
        const std::string id = text("id");
        originals_.erase(id);
        prepared_.erase(id);
        return reply(true);
    }

    if (cmd == "track") {
        Command c;
        c.type = CommandType::SetTrack;
        c.track = static_cast<int>(integer("index", 0));
        c.gain = static_cast<float>(number("gain", 1.0));
        c.pan = static_cast<float>(number("pan", 0.0));
        c.flagA = flag("mute", false);
        c.flagB = flag("solo", false);
        c.flagC = flag("armed", false);
        return reply(mixer_.post(c), "the engine is not accepting commands");
    }

    if (cmd == "addClip") {
        const std::string bufferId = text("buffer");
        auto it = prepared_.find(bufferId);
        if (it == prepared_.end()) return reply(false, "no such buffer: " + bufferId);

        const double trimStart = number("trimStart", 0.0);
        const double trimEnd = number("trimEnd", it->second->seconds());

        Command c;
        c.type = CommandType::AddClip;
        c.clipId = nextClipId_++;
        c.track = static_cast<int>(integer("track", 0));
        c.buffer = it->second.get();
        c.startFrame = frames(number("start", 0.0));
        c.trimStartFrame = frames(trimStart);
        c.lengthFrames = frames((std::max)(0.0, trimEnd - trimStart));
        c.gain = static_cast<float>(number("gain", 1.0));
        if (!mixer_.post(c)) return reply(false, "the engine is not accepting commands");

        json::Writer w;
        w.openObject().field("ok", true).field("clipId", static_cast<long long>(c.clipId)).closeObject();
        return w.str();
    }

    if (cmd == "removeClip") {
        Command c;
        c.type = CommandType::RemoveClip;
        c.clipId = integer("clipId", 0);
        return reply(mixer_.post(c));
    }

    if (cmd == "clearClips") {
        Command c;
        c.type = CommandType::ClearClips;
        return reply(mixer_.post(c));
    }

    if (cmd == "play" || cmd == "stop") {
        Command c;
        c.type = CommandType::Transport;
        c.flagA = cmd == "play";
        return reply(mixer_.post(c));
    }

    if (cmd == "seek") {
        Command c;
        c.type = CommandType::Seek;
        c.startFrame = frames(number("seconds", 0.0));
        return reply(mixer_.post(c));
    }

    if (cmd == "loop") {
        Command c;
        c.type = CommandType::SetLoop;
        c.flagA = flag("enabled", false);
        c.startFrame = frames(number("start", 0.0));
        c.lengthFrames = frames(number("end", 0.0));
        return reply(mixer_.post(c));
    }

    if (cmd == "master") {
        Command c;
        c.type = CommandType::SetMaster;
        c.gain = static_cast<float>(number("gain", 1.0));
        return reply(mixer_.post(c));
    }

    if (cmd == "tempo") {
        Command c;
        c.type = CommandType::SetTempo;
        c.value = number("bpm", 120.0);
        return reply(mixer_.post(c));
    }

    // ── pattern sequencer ────────────────────────────────────────────────
    if (cmd == "rackChannel") {
        // A sampler instrument on a channel: the sample must already be loaded
        // (load id path), and its pointer stays valid while it stays loaded.
        const std::string id = text("id");
        auto it = prepared_.find(id);
        if (it == prepared_.end()) return reply(false, "load the sample first (load id path)");
        auto instrument = std::unique_ptr<Instrument>(createInstrument(InstrumentKind::Sampler, it->second.get()));
        const auto rate = device_.status().sampleRate;
        instrument->prepare(rate > 0 ? rate : 48000.0);

        Command c;
        c.type = CommandType::RackChannel;
        c.track = static_cast<int>(integer("channel", 0));
        c.slot = static_cast<int>(integer("mixerTrack", -1));
        c.instrument = instrument.get();
        c.gain = static_cast<float>(number("gain", 1.0));
        c.pan = static_cast<float>(number("pan", 0.0));
        c.flagA = flag("enabled", true);
        instruments_.push_back(std::move(instrument));
        return reply(mixer_.post(c));
    }

    if (cmd == "rackSynth") {
        // The native synthesizer: no sample, its own oscillators, envelope
        // and filter. Parameters arrive afterwards as instrumentParam.
        auto instrument = std::unique_ptr<Instrument>(createInstrument(InstrumentKind::Synth, nullptr));
        const auto rate = device_.status().sampleRate;
        instrument->prepare(rate > 0 ? rate : 48000.0);

        Command c;
        c.type = CommandType::RackChannel;
        c.track = static_cast<int>(integer("channel", 0));
        c.slot = static_cast<int>(integer("mixerTrack", -1));
        c.instrument = instrument.get();
        c.gain = static_cast<float>(number("gain", 1.0));
        c.pan = static_cast<float>(number("pan", 0.0));
        c.flagA = flag("enabled", true);
        instruments_.push_back(std::move(instrument));
        return reply(mixer_.post(c));
    }

    if (cmd == "instrumentParam") {
        Command c;
        c.type = CommandType::RackParam;
        c.track = static_cast<int>(integer("channel", 0));
        c.paramIndex = static_cast<int>(integer("param", 0));
        c.value = number("value", 0.0);
        return reply(mixer_.post(c));
    }

    if (cmd == "insertNative") {
        // Creates one of Cashout's own effects and puts it in a mixer slot.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        const std::string kindId = text("kind");
        int count = 0;
        const NativeEffectDescriptor* catalog = nativeEffectCatalog(count);
        NativeEffectKind kind = NativeEffectKind::Eq;
        bool found = false;
        for (int i = 0; i < count; ++i) {
            if (kindId == catalog[i].id) { kind = catalog[i].kind; found = true; break; }
        }
        if (!found) return reply(false, "unknown native effect: " + kindId);

        const auto status = device_.status();
        const double rate = status.sampleRate > 0 ? status.sampleRate : 48000.0;
        const int frames = status.bufferFrames > 0 ? static_cast<int>(status.bufferFrames) : 1024;
        auto effect = std::unique_ptr<InsertProcessor>(createNativeEffect(kind, rate, frames));

        Command c;
        c.type = CommandType::SetInsert;
        c.track = track;
        c.slot = slot;
        c.insert = effect.get();
        nativeInserts_.push_back(std::move(effect));
        return reply(mixer_.post(c));
    }

    if (cmd == "insertParam") {
        Command c;
        c.type = CommandType::InsertParameter;
        c.track = static_cast<int>(integer("track", 0));
        c.slot = static_cast<int>(integer("slot", 0));
        c.paramIndex = static_cast<int>(integer("param", 0));
        c.value = number("value", 0.0);
        return reply(mixer_.post(c));
    }

    if (cmd == "insertBypass") {
        Command c;
        c.type = CommandType::InsertBypass;
        c.track = static_cast<int>(integer("track", 0));
        c.slot = static_cast<int>(integer("slot", 0));
        c.flagA = flag("bypass", false);
        return reply(mixer_.post(c));
    }

    // ── automation ──────────────────────────────────────────────────────
    if (cmd == "autoLane") {
        Command c;
        c.type = CommandType::AutoLane;
        c.automationId = static_cast<int>(integer("id", -1));
        c.automationKind = static_cast<int>(integer("kind", 0));
        c.track = static_cast<int>(integer("track", 0));
        c.slot = static_cast<int>(integer("slot", 0));
        c.paramIndex = static_cast<int>(integer("param", 0));
        c.automationStart = number("start", 0.0);
        c.automationLength = number("length", 10.0);
        c.flagA = flag("loop", true);
        c.flagB = flag("enabled", true);
        if (c.automationId < 0) return reply(false, "autoLane needs an id");
        return reply(mixer_.post(c));
    }

    if (cmd == "autoPoint") {
        Command c;
        c.type = CommandType::AutoPoint;
        c.automationId = static_cast<int>(integer("id", -1));
        c.automationPosition = number("position", 0.0);
        c.automationValue = static_cast<float>(number("value", 0.0));
        c.automationCurve = static_cast<int>(integer("curve", 1));
        if (c.automationId < 0) return reply(false, "autoPoint needs an id");
        return reply(mixer_.post(c));
    }

    if (cmd == "autoEnable") {
        Command c;
        c.type = CommandType::AutoEnable;
        c.automationId = static_cast<int>(integer("id", -1));
        c.flagB = flag("enabled", true);
        return reply(mixer_.post(c));
    }

    if (cmd == "autoClear") {
        Command c;
        c.type = CommandType::AutoClear;
        return reply(mixer_.post(c));
    }

    if (cmd == "patternConfig") {
        Command c;
        c.type = CommandType::PatternConfig;
        c.track = static_cast<int>(integer("stepsPerBar", 16));
        c.slot = static_cast<int>(integer("bars", 1));
        c.value = number("swing", 0.0);
        return reply(mixer_.post(c));
    }

    if (cmd == "patternNote") {
        Command c;
        c.type = CommandType::PatternNote;
        c.track = static_cast<int>(integer("channel", 0));
        c.noteStep = number("step", 0.0);
        c.noteKey = static_cast<int>(integer("key", 60));
        c.gain = static_cast<float>(number("velocity", 1.0));
        c.noteLength = number("length", 0.0);
        c.expression = static_cast<float>(number("expression", -1.0));
        return reply(mixer_.post(c));
    }

    if (cmd == "patternClear") {
        Command c;
        c.type = CommandType::PatternClear;
        c.track = static_cast<int>(integer("channel", -1));
        return reply(mixer_.post(c));
    }

    if (cmd == "rackPlay") {
        Command c;
        c.type = CommandType::RackTransport;
        c.flagA = flag("play", true);
        return reply(mixer_.post(c));
    }

    if (cmd == "renderRack") {
        // Offline bounce of the pattern through the same mixer and sequencer
        // the device runs. Refused while the device is open: rendering would
        // interleave with the audio callback.
        const std::string path = text("path");
        if (path.empty()) return reply(false, "renderRack needs path");
        if (device_.status().open) return reply(false, "close the audio device before rendering");

        const double seconds = (std::max)(0.1, number("seconds", 2.0));
        const std::uint32_t rate = 48000;
        const std::uint32_t block = 512;
        if (!mixer_.prepared()) mixer_.prepare(rate, block);

        Command tempo;
        tempo.type = CommandType::SetTempo;
        tempo.value = number("bpm", 120.0);
        mixer_.post(tempo);

        const int blocks = static_cast<int>(std::ceil(seconds * rate / block));
        std::vector<float> interleaved(static_cast<std::size_t>(block) * 2);
        std::vector<float> all;
        all.reserve(static_cast<std::size_t>(blocks) * block * 2);
        for (int b = 0; b < blocks; ++b) {
            // The same MIDI drain the device callback runs: injected or queued
            // events are processed in the offline path too, so a render is a
            // faithful test of routing and recording.
            drainMidi();
            mixer_.render(interleaved.data(), block, 2);
            all.insert(all.end(), interleaved.begin(), interleaved.end());
        }

        std::string error;
        if (!writeWavFile(path, all.data(), all.size() / 2, 2, rate, error)) return reply(false, error);

        json::Writer w;
        w.openObject().field("ok", true).field("path", path).field("seconds", seconds).closeObject();
        return w.str();
    }

    // ── native MIDI ─────────────────────────────────────────────────────
    if (cmd == "midiInject") {
        // Deterministic MIDI source for tests: it enters the same queue the
        // driver feeds, so the whole routing path runs without hardware.
        midi_.inject(static_cast<std::uint8_t>(integer("status", 0)),
                     static_cast<std::uint8_t>(integer("data1", 0)),
                     static_cast<std::uint8_t>(integer("data2", 0)));
        return reply(true);
    }

    if (cmd == "midiDevices") {
        json::Writer w;
        w.openObject().field("ok", true).openArray("devices");
        for (const auto& info : midi_.devices()) {
            w.openObject()
                .field("index", static_cast<long long>(info.index))
                .field("name", info.name)
                .closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "midiOpen") {
        std::string error;
        if (!midi_.open(static_cast<int>(integer("device", 0)), error)) return reply(false, error);
        return reply(true);
    }

    if (cmd == "midiClose") {
        midi_.close();
        midiPanic_.store(true, std::memory_order_relaxed);
        return reply(true);
    }

    if (cmd == "midiStatus") {
        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("open", midi_.isOpen())
            .field("device", static_cast<long long>(midi_.device()))
            .field("name", midi_.name())
            .field("channel", static_cast<long long>(midiChannel_.load()))
            .field("monitor", midiMonitor_.load())
            .field("record", midiRecord_.load())
            .field("dropped", static_cast<long long>(midi_.dropped()))
            .closeObject();
        return w.str();
    }

    if (cmd == "midiRoute") {
        midiChannel_.store(static_cast<int>(integer("channel", 0)), std::memory_order_relaxed);
        midiMonitor_.store(flag("monitor", true), std::memory_order_relaxed);
        return reply(true);
    }

    if (cmd == "midiRecord") {
        midiRecord_.store(flag("record", false), std::memory_order_relaxed);
        return reply(true);
    }

    if (cmd == "midiPanic") {
        midiPanic_.store(true, std::memory_order_relaxed);
        return reply(true);
    }

    if (cmd == "midiTake") {
        // Recorded notes are queued by the audio thread and drained here, on
        // the control thread; the queue is the only shared state.
        json::Writer w;
        w.openObject().field("ok", true).openArray("notes");
        RecordedNote note;
        while (recordedMidi_.pop(note)) {
            w.openObject()
                .field("key", static_cast<long long>(note.key))
                .field("start", note.start)
                .field("length", note.length)
                .field("velocity", static_cast<double>(note.velocity))
                .closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "midiInject") {
        // Deterministic test source: same queue as the hardware driver.
        midi_.inject(
            static_cast<std::uint8_t>(integer("status", 0x90)),
            static_cast<std::uint8_t>(integer("data1", 60)),
            static_cast<std::uint8_t>(integer("data2", 100)));
        return reply(true);
    }

    if (cmd == "route" || cmd == "send") {
        // The destination must be a later track: the mixer renders in index
        // order, so that is what makes routing acyclic without a graph sort.
        Command c;
        c.type = cmd == "route" ? CommandType::SetRoute : CommandType::SetSend;
        c.track = static_cast<int>(integer("source", 0));
        c.slot = static_cast<int>(integer("destination", -1));
        c.gain = static_cast<float>(number("gain", 1.0));
        c.flagA = flag("enabled", true);
        if (c.flagA && (c.slot <= c.track || c.slot >= kMaxTracks)) {
            return reply(false, "destination must be a later track (routing is acyclic)");
        }
        return reply(mixer_.post(c));
    }

    if (cmd == "monitor") {
        Command c;
        c.type = CommandType::InputMonitor;
        c.flagA = flag("enabled", true);
        c.gain = static_cast<float>(number("gain", 1.0));
        return reply(mixer_.post(c));
    }

    if (cmd == "recordInput") {
        Command c;
        c.type = CommandType::InputRecord;
        c.flagA = flag("start", true);
        return reply(mixer_.post(c));
    }

    if (cmd == "inputInject") {
        // Deterministic input for tests (the WASAPI input feeds the same ring).
        const std::string id = text("id");
        auto it = prepared_.find(id);
        if (it == prepared_.end()) return reply(false, "load the sample first (load id path)");
        Command c;
        c.type = CommandType::InputInject;
        c.buffer = it->second.get();
        return reply(mixer_.post(c));
    }

    if (cmd == "inputDevices") {
        json::Writer w;
        w.openObject().field("ok", true).openArray("devices");
        for (const auto& info : enumerateInputDevices()) {
            w.openObject()
                .field("id", info.id)
                .field("name", info.name)
                .field("mixRate", static_cast<long long>(info.mixRate))
                .field("channels", info.mixChannels)
                .closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "inputOpen") {
        std::string error;
        if (!inputDevice_.open(text("device"), mixer_.inputRing(), error)) return reply(false, error);
        json::Writer w;
        w.openObject().field("ok", true).field("name", inputDevice_.name()).closeObject();
        return w.str();
    }

    if (cmd == "inputClose") {
        inputDevice_.close();
        return reply(true);
    }

    if (cmd == "inputStatus") {
        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("open", inputDevice_.isOpen())
            .field("name", inputDevice_.name())
            .closeObject();
        return w.str();
    }

    if (cmd == "saveRecording") {        const std::string path = text("path");
        if (path.empty()) return reply(false, "saveRecording needs a path");
        std::vector<float> audio;
        const std::size_t frames = mixer_.takeRecorded(audio);
        if (frames == 0) return reply(false, "nothing was recorded");
        const auto rate = static_cast<std::uint32_t>(mixer_.inputSampleRate());
        std::string error;
        if (!writeWavFile(path, audio.data(), frames, 2, rate, error)) return reply(false, error);
        json::Writer w;
        w.openObject().field("ok", true).field("path", path)
            .field("frames", static_cast<long long>(frames))
            .field("seconds", static_cast<double>(frames) / (rate > 0 ? rate : 48000)).closeObject();
        return w.str();
    }

    if (cmd == "sidechain") {
        // The source must be an earlier track: the mixer renders in index
        // order, so only then is the key available in the same block.
        Command c;
        c.type = CommandType::SetSidechain;
        c.track = static_cast<int>(integer("track", 0));
        c.slot = static_cast<int>(integer("slot", 0));
        c.value = static_cast<double>(integer("source", -1));
        if (c.value >= c.track) return reply(false, "the sidechain source must be an earlier track");
        return reply(mixer_.post(c));
    }

    if (cmd == "meters") {
        json::Writer w;
        w.openObject().field("ok", true).openArray("tracks");
        const int count = static_cast<int>(integer("count", 16));
        for (int t = 0; t < count && t < kMaxTracks; ++t) {
            float l = 0.0f, r = 0.0f;
            mixer_.trackPeaks(t, l, r);
            w.openObject().field("l", static_cast<double>(l)).field("r", static_cast<double>(r)).closeObject();
        }
        w.closeArray();
        const auto snap = mixer_.snapshot();
        w.field("masterL", static_cast<double>(snap.masterPeakL))
            .field("masterR", static_cast<double>(snap.masterPeakR))
            .field("position", snap.positionSeconds)
            .closeObject();
        return w.str();
    }

    if (cmd == "analyze" || cmd == "masterFile") {
        const std::string path = text("path");
        if (path.empty()) return reply(false, "give it a file to work on");

        std::string error;
        auto audio = readWavFile(path, error);
        if (!audio) return reply(false, error);
        // Measurement happens at 48kHz because that is the rate BS.1770's
        // published K-weighting coefficients are for. Resampling once here
        // is exact; re-deriving the filters per rate is not worth it.
        audio = resampleTo(audio, 48000);

        if (cmd == "analyze") {
            const auto analysis = analyse(audio);
            json::Writer w;
            w.openObject().field("ok", true);
            writeAnalysis(w, "analysis", analysis);
            writeHarmony(w, dsp::analyseHarmony(audio->channels, audio->sampleRate));
            w.closeObject();
            return w.str();
        }

        MasteringTarget target;
        const std::string referencePath = text("reference");
        if (!referencePath.empty()) {
            auto reference = readWavFile(referencePath, error);
            if (!reference) return reply(false, "reference: " + error);
            reference = resampleTo(reference, 48000);
            target = targetFromReference(analyse(reference), "reference");
        } else {
            target = targetByName(text("target").empty() ? "streaming" : text("target"));
        }
        // An explicit loudness always wins over the preset's, so a rap
        // curve can be delivered at -14 for streaming without giving up
        // the tonal balance that makes it a rap master.
        auto lufsIt = request.find("lufs");
        if (lufsIt != request.end()) target.targetLufs = lufsIt->second.asNumber();
        auto ceilingIt = request.find("ceiling");
        if (ceilingIt != request.end()) target.ceilingDbTp = ceilingIt->second.asNumber();

        const auto result = master(audio, target);
        if (!result.audio) return reply(false, "nothing to master");

        const std::string outPath = text("out");
        if (outPath.empty()) return reply(false, "masterFile needs an out path");
        std::vector<float> interleaved(result.audio->frames() * 2);
        for (std::size_t i = 0; i < result.audio->frames(); ++i) {
            interleaved[i * 2] = result.audio->channels[0][i];
            interleaved[i * 2 + 1] = result.audio->channels[1][i];
        }
        if (!writeWavFile(outPath, interleaved.data(), result.audio->frames(), 2,
                          result.audio->sampleRate, error)) {
            return reply(false, error);
        }

        json::Writer w;
        w.openObject().field("ok", true).field("out", outPath).field("target", target.name)
            .field("targetLufs", target.targetLufs);
        writeAnalysis(w, "before", result.before);
        writeAnalysis(w, "after", result.after);
        writePlan(w, result.plan);
        w.closeObject();
        return w.str();
    }

    if (cmd == "targets") {
        json::Writer w;
        w.openObject().field("ok", true).openArray("targets");
        for (const auto& name : targetNames()) {
            const auto t = targetByName(name);
            w.openObject().field("name", name).field("lufs", t.targetLufs)
                .field("ceiling", t.ceilingDbTp).closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "listen") {
        // The co-producer's ear. Same ring the retrospective capture reads,
        // but measured in memory rather than written out - this gets polled
        // every couple of seconds while someone works, and a WAV per poll
        // would be a gigabyte an hour of disk churn for numbers nobody
        // keeps.
        const auto status = device_.status();
        if (!status.open) return reply(false, "the engine is not playing anything");

        double seconds = 8.0;
        auto secondsIt = request.find("seconds");
        if (secondsIt != request.end()) seconds = secondsIt->second.asNumber();

        auto& ring = mixer_.capture();
        const std::size_t wanted =
            (std::min)(ring.capacityFrames(),
                       static_cast<std::size_t>(seconds * status.sampleRate));
        if (wanted < status.sampleRate) return reply(false, "not enough audio yet");

        std::vector<float> interleaved(wanted * 2, 0.0f);
        ring.readLatest(interleaved.data(), wanted);

        auto window = std::make_shared<AudioBuffer>();
        window->sampleRate = status.sampleRate;
        window->channels.assign(2, std::vector<float>(wanted, 0.0f));
        for (std::size_t i = 0; i < wanted; ++i) {
            window->channels[0][i] = interleaved[i * 2];
            window->channels[1][i] = interleaved[i * 2 + 1];
        }

        // Silence is not a mix problem, and measuring it produces a page of
        // alarming numbers about nothing.
        double energy = 0.0;
        for (std::size_t i = 0; i < wanted * 2; ++i) energy += std::fabs(interleaved[i]);
        if (energy / (wanted * 2) < 1e-5) {
            json::Writer w;
            w.openObject().field("ok", true).field("silent", true).closeObject();
            return w.str();
        }

        const auto analysis = analyse(window);
        json::Writer w;
        w.openObject().field("ok", true).field("silent", false)
            .field("position", mixer_.snapshot().positionSeconds);
        writeAnalysis(w, "analysis", analysis);
        writeHarmony(w, dsp::analyseHarmony(window->channels, window->sampleRate));
        w.openArray("tracks");
        const int count = static_cast<int>(
            request.count("tracks") ? request.at("tracks").asInt() : 16);
        for (int t = 0; t < count && t < kMaxTracks; ++t) {
            float l = 0.0f, r = 0.0f;
            mixer_.trackPeaks(t, l, r);
            w.openObject().field("l", static_cast<double>(l))
                .field("r", static_cast<double>(r)).closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "capture") return commitCapture(request);

#if CASHOUT_ENGINE_VST3
    if (cmd == "insert") {
        const std::string path = text("path");
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        const auto status = device_.status();

        if (path.empty()) {
            Command c;
            c.type = CommandType::SetInsert;
            c.track = track;
            c.slot = slot;
            c.insert = nullptr;
            vstSlots_.erase({track, slot});
            return reply(mixer_.post(c));
        }

        std::string error;
        // A generous maximum block, not the device's exact one: the mixer can
        // render a larger block than the device's (an offline render uses
        // 512), and VstInsert processes at most maxFrames per call - a
        // smaller value would silently truncate every block.
        const std::uint32_t block =
            (std::max)(status.bufferFrames > 0 ? status.bufferFrames : 512u, 4096u);
        std::unique_ptr<VstInsert> insert(loadInsertGuarded(
            path, status.sampleRate > 0 ? status.sampleRate : 48000, block, error));
        if (!insert) return reply(false, error);

        Command c;
        c.type = CommandType::SetInsert;
        c.track = track;
        c.slot = slot;
        c.insert = insert.get();
        if (!mixer_.post(c)) return reply(false, "the engine is not accepting commands");
        // Kept alive for the life of the process. Unloading a plugin the
        // audio thread might still be inside needs a retire handshake, and
        // holding a few megabytes is the cheaper correctness.
        inserts_.push_back(std::move(insert));
        vstSlots_[{track, slot}] = inserts_.back().get();

        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("name", inserts_.back()->name())
            .field("sandboxed", inserts_.back()->isSandboxed())
            .field("alive", !inserts_.back()->isDead())
            .field("workerPid", static_cast<long long>(inserts_.back()->workerPid()))
            .field("parameters", static_cast<long long>(inserts_.back()->parameterCount()))
            .field("controllerParameters", static_cast<long long>(inserts_.back()->controllerParameterCount()))
            .field("componentParameters", static_cast<long long>(inserts_.back()->componentParameterCount()))
            .field("componentState", static_cast<long long>(inserts_.back()->componentStateResult()))
            .field("hostRequests", static_cast<long long>(inserts_.back()->hostRequests()))
            .field("hostCreated", static_cast<long long>(inserts_.back()->hostCreated()))
            .field("hostRequestCid", inserts_.back()->hostRequestCid())
            .field("units", static_cast<long long>(inserts_.back()->unitCount()))
            .field("programs", static_cast<long long>(inserts_.back()->programListCount()))
            .closeObject();
        return w.str();
    }

    if (cmd == "insertParams") {
        // The plugin's real parameter list, by stable ParamID.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        VstInsert* vst = it->second;

        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("name", vst->name())
            .field("count", static_cast<long long>(vst->parameterCount()))
            .openArray("parameters");
        for (int i = 0; i < vst->parameterCount(); ++i) {
            w.openObject()
                .field("index", static_cast<long long>(i))
                .field("id", static_cast<long long>(vst->parameterId(i)))
                .field("name", vst->parameterName(i))
                .field("value", static_cast<double>(vst->parameterValue(i)))
                .closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "insertParamId") {        // Stable-ID control, used by automation and the acceptance test.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        const auto id = static_cast<std::uint32_t>(integer("id", 0));
        const double value = number("value", 0.0);
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        it->second->setParameter(id, value);
        return reply(true);
    }

    if (cmd == "insertExpressions") {
        // Note-expression types the plugin supports, for the UI and tests.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        VstInsert* vst = it->second;
        const int count = vst->expressionCount();
        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("count", static_cast<long long>(count))
            .openArray("expressions");
        for (int i = 0; i < count; ++i) {
            int typeId = 0;
            std::string title;
            double minimum = 0, maximum = 0, defaultValue = 0;
            if (!vst->expressionInfo(i, typeId, title, minimum, maximum, defaultValue)) continue;
            w.openObject()
                .field("index", static_cast<long long>(i))
                .field("typeId", static_cast<long long>(typeId))
                .field("title", title)
                .field("min", minimum)
                .field("max", maximum)
                .field("default", defaultValue)
                .closeObject();
        }
        w.closeArray().closeObject();
        return w.str();
    }

    if (cmd == "insertExpression") {
        // A per-note expression for the note sounding on `key`.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        it->second->noteExpression(
            static_cast<int>(integer("channel", 0)),
            static_cast<int>(integer("key", 60)),
            static_cast<int>(integer("typeId", 0)),
            number("value", 0.5),
            static_cast<int>(integer("offset", 0)));
        return reply(true);
    }

    if (cmd == "insertState") {
        // The plugin's own state, for saving it in the project.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        json::Writer w;
        w.openObject().field("ok", true).field("state", it->second->getState()).closeObject();
        return w.str();
    }

    if (cmd == "insertSetState") {
        // Reopening a project: the plugin gets its state back.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        if (!it->second->setState(text("state"))) return reply(false, "the plugin refused the state");
        return reply(true);
    }

    if (cmd == "insertProbe") {
        // Runtime diagnostic for the ABI investigation: does a parameter
        // write/read round-trip on this plugin's controller?
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        VstInsert* vst = it->second;
        const double before = vst->parameterValueById(0);
        vst->setParameter(0u, 0.25);
        const double after = vst->parameterValueById(0);

        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("sandboxed", vst->isSandboxed())
            .field("alive", !vst->isDead())
            .field("workerPid", static_cast<long long>(vst->workerPid()))
            .field("crashError", vst->crashError())
            .field("count", static_cast<long long>(vst->controllerParameterCount()))
            .field("before", before)
            .field("after", after)
            .field("processCalls", static_cast<long long>(vst->processCalls()))
            .field("changeBlocks", static_cast<long long>(vst->changeBlocks()))
            .field("lastChangeId", static_cast<long long>(vst->lastChangeId()))
            .field("lastProcessResult", static_cast<long long>(vst->lastProcessResult()))
            .field("vtableModule", vst->vtableModule())
            .field("slot0", vst->vtableEntry(0))
            .field("slot8", vst->vtableEntry(8))
            .closeObject();
        return w.str();
    }

    if (cmd == "insertCrashTest") {
        // Test-only command: crashes the out-of-process plugin worker to
        // verify the engine detects the death and keeps running.
        const int track = static_cast<int>(integer("track", 0));
        const int slot = static_cast<int>(integer("slot", 0));
        auto it = vstSlots_.find({track, slot});
        if (it == vstSlots_.end()) return reply(false, "no VST3 insert in that slot");
        VstInsert* vst = it->second;
        vst->crashForTest();
        json::Writer w;
        w.openObject()
            .field("ok", true)
            .field("sandboxed", vst->isSandboxed())
            .field("alive", !vst->isDead())
            .field("crashError", vst->crashError())
            .closeObject();
        return w.str();
    }
#endif

    return reply(false, "unknown command: " + cmd);
}

int serve(int port) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::fprintf(stderr, "winsock failed to start\n");
        return 1;
    }

    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) {
        std::fprintf(stderr, "could not create the control socket\n");
        return 1;
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<u_short>(port));
    // Loopback, hard-coded. The engine has no authentication and no reason
    // to acquire any: it is an implementation detail of one machine's
    // studio, and binding it anywhere else would hand the whole mixer to
    // the network.
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
        std::fprintf(stderr, "port %d is already in use\n", port);
        closesocket(listener);
        return 1;
    }
    listen(listener, 4);

    // Printed so a parent process can wait for readiness on stdout rather
    // than polling the port.
    std::printf("cashout-engine listening on 127.0.0.1:%d\n", port);
    std::fflush(stdout);

    // The engine owns the mixer, its clip table and the sequencer's voice
    // pool: comfortably more than the default stack allows, so it lives on
    // the heap. It used to fit on the stack before the sequencer existed.
    auto engine = std::make_unique<Engine>();

    for (;;) {
        SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) break;

        // Nagle off: these are tiny request/response pairs, and a 40ms delay
        // waiting for a full segment is an eternity on a fader move.
        BOOL noDelay = TRUE;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay),
                   sizeof(noDelay));

        std::string pending;
        char chunk[4096];
        for (;;) {
            const int got = recv(client, chunk, sizeof(chunk), 0);
            if (got <= 0) break;
            pending.append(chunk, static_cast<std::size_t>(got));

            std::size_t newline;
            while ((newline = pending.find('\n')) != std::string::npos) {
                const std::string line = pending.substr(0, newline);
                pending.erase(0, newline + 1);
                if (line.empty()) continue;

                std::string response = engine->handle(line);
                response += '\n';
                int sent = 0;
                while (sent < static_cast<int>(response.size())) {
                    const int wrote = send(client, response.data() + sent,
                                           static_cast<int>(response.size()) - sent, 0);
                    if (wrote <= 0) break;
                    sent += wrote;
                }
            }
        }
        closesocket(client);
    }

    closesocket(listener);
    WSACleanup();
    return 0;
}

}  // namespace
}  // namespace cashout

int main(int argc, char** argv) {
#if CASHOUT_ENGINE_VST3
    if (argc >= 4 && std::string(argv[1]) == "--vst-worker") {
        const std::string prefix = argv[2];
        const unsigned long parentPid = std::strtoul(argv[3], nullptr, 10);
        return cashout::runVstSandboxWorker(prefix, parentPid);
    }
#endif

    // Before anything else touches COM. Plugin DLLs are loaded on this
    // thread and expect an apartment that already exists; the standalone
    // host learned that the hard way when Serum faulted on a thread that
    // had been made MTA by the device enumerator first.
    OleInitialize(nullptr);

    int port = 9310;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
    }
    return cashout::serve(port);
}
