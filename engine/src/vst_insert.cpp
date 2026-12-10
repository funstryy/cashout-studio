#include "vst_insert.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/ivstunits.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstnoteexpression.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/common/memorystream.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

// One host application object for every plugin in the process. The SDK hands
// this to each plugin as its host context; plugins query it for interfaces
// (IMessage, IAttributeList, ...) and expect it to outlive them.
HostApplication& hostApplication() {
    static HostApplication instance;
    return instance;
}

// The host side of IComponentHandler: a plugin calls back here when its editor
// edits a parameter. The editor host in Cashout is a separate process today, so
// this only needs to satisfy the contract; automation state is not driven from
// it. Keeping it minimal avoids a second source of parameter changes.
class ComponentHandler final : public IComponentHandler {
public:
    tresult PLUGIN_API queryInterface (const TUID iid, void** obj) override {
        if (FUnknownPrivate::iidEqual (iid, IComponentHandler::iid)) {
            *obj = static_cast<IComponentHandler*> (this);
            addRef ();
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef () override { return 1; }
    uint32 PLUGIN_API release () override { return 1; }
    tresult PLUGIN_API beginEdit (ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit (ParamID, ParamValue) override { return kResultOk; }
    tresult PLUGIN_API endEdit (ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent (int32) override { return kResultOk; }
};

// The raw 16 TUID bytes as 32 hex characters, in declaration order. Enough to
// identify a requested class id against the SDK headers without guessing a
// GUID's field endianness.
std::string tuidText (const TUID tuid) {
    static const char* digits = "0123456789abcdef";
    std::string text;
    text.reserve (32);
    for (int i = 0; i < 16; ++i) {
        const unsigned char byte = static_cast<unsigned char> (tuid[i]);
        text.push_back (digits[byte >> 4]);
        text.push_back (digits[byte & 0x0f]);
    }
    return text;
}

// Wraps the SDK's host application to count the objects a plugin asks the
// host to create during initialization. Unlike the first attempt, this one
// returns ITSELF for IHostApplication::iid - otherwise the plugin receives the
// inner object and its calls (and reference counting) never reach the wrapper
// - and it owns an atomic reference count that never deletes the
// process-lifetime singleton.
class LoggingHost final : public IHostApplication {
public:
    explicit LoggingHost (FUnknown* inner) : inner_ (inner) {
        FUnknownPtr<IHostApplication> app (inner);
        app_ = app.get ();
    }

    tresult PLUGIN_API queryInterface (const TUID iid, void** obj) override {
        if (FUnknownPrivate::iidEqual (iid, IHostApplication::iid)) {
            *obj = static_cast<IHostApplication*> (this);
            addRef ();
            return kResultOk;
        }
        return inner_->queryInterface (iid, obj);
    }
    uint32 PLUGIN_API addRef () override { return static_cast<uint32> (++refs_); }
    uint32 PLUGIN_API release () override {
        // Never delete: the context lives for the whole process.
        if (refs_.load () > 0) --refs_;
        return static_cast<uint32> (refs_.load ());
    }
    tresult PLUGIN_API getName (String128 name) override {
        return app_ ? app_->getName (name) : kNotImplemented;
    }
    tresult PLUGIN_API createInstance (TUID cid, TUID iid, void** obj) override {
        ++requests_;
        const tresult result = app_ ? app_->createInstance (cid, iid, obj) : kNotImplemented;
        if (result == kResultOk) {
            ++created_;
            return result;
        }
        // Diagnostic encoding for the load reply: a refused request is stored
        // as -code, so hostCreated says WHICH interface was wanted:
        // 1 IMessage, 2 IAttributeList, 3 IPlugInterfaceSupport, 9 other.
        int code = 9;
        if (FUnknownPrivate::iidEqual (iid, IMessage::iid)) code = 1;
        else if (FUnknownPrivate::iidEqual (iid, IAttributeList::iid)) code = 2;
        else if (FUnknownPrivate::iidEqual (iid, IPlugInterfaceSupport::iid)) code = 3;
        created_ = -code;
        // The class id the plugin asked for. It is the missing half of the
        // diagnostic: the iid says which interface, this says whose object.
        requestCid_ = tuidText (cid);
        return result;
    }

    void reset () { requests_ = 0; created_ = 0; requestCid_.clear (); }
    int requests () const { return requests_; }
    int created () const { return created_; }
    const std::string& requestCid () const { return requestCid_; }

private:
    IPtr<FUnknown> inner_;
    IHostApplication* app_{nullptr};
    std::atomic<int> refs_{1};
    std::atomic<int> requests_{0};
    std::atomic<int> created_{0};
    std::string requestCid_;
};

LoggingHost* loggingHost () {
    static LoggingHost* host = [] {
        FUnknown* inner = PluginContextFactory::instance ().getPluginContext ();
        // Nothing installs a context at startup, so without this fallback the
        // wrapper has nothing to forward createInstance to and every plugin
        // request is refused - which is exactly what the commercial
        // controllers were seeing.
        if (!inner) inner = &hostApplication ();
        auto* wrapper = new LoggingHost (inner);
        PluginContextFactory::instance ().setPluginContext (wrapper);
        return wrapper;
    }();
    return host;
}

} // namespace

namespace cashout {

class InProcessVstInsert final : public VstInsert {
public:
    InProcessVstInsert();
    ~InProcessVstInsert() override;

    static std::unique_ptr<VstInsert> load(const std::string& path, double sampleRate,
                                           std::uint32_t maxFrames, std::string& error);

    void process(float* const* channels, int channelCount, std::uint32_t frames) override;
    void reset(double sampleRate, std::uint32_t maxFrames) override;
    const char* name() const override;

    void setParameter(int index, float value) override;
    void setParameterAt(int index, float value, int sampleOffset) override;
    void noteOn(int channel, int key, float velocity) override;
    void noteOff(int channel, int key) override;
    void noteOnAt(int channel, int key, float velocity, int sampleOffset, int lengthFrames) override;
    void controlChange(int channel, int controller, float value) override;
    void noteExpression(int channel, int key, int typeId, double value, int sampleOffset) override;

    int parameterCount() const override;
    int controllerParameterCount() const override;
    int componentStateResult() const override;
    int unitCount() const override;
    int programListCount() const override;
    int componentParameterCount() const override;
    int hostRequests() const override;
    int hostCreated() const override;
    std::string hostRequestCid() const override;
    int processCalls() const override;
    int changeBlocks() const override;
    int lastChangeId() const override;
    int lastProcessResult() const override;
    std::string getState() override;
    bool setState(const std::string& hex) override;
    int expressionCount() const override;
    bool expressionInfo(int index, int& typeId, std::string& title, double& minimum,
                        double& maximum, double& defaultValue) const override;
    std::uint32_t parameterId(int index) const override;
    std::string parameterName(int index) const override;
    float parameterValue(int index) const override;
    int latencySamples() const override;
    void setParameter(std::uint32_t id, double normalised) override;
    void setParameterAt(std::uint32_t id, double normalised, int sampleOffset) override;
    double parameterValueById(std::uint32_t id) const override;
    std::string vtableModule() const override;
    std::string vtableEntry(int index) const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct InProcessVstInsert::Impl {
    VST3::Hosting::Module::Ptr module;
    IPtr<PlugProvider> provider;
    IPtr<IComponent> component;
    IPtr<IAudioProcessor> processor;
    IPtr<IEditController> controller;

    // Host-side callbacks for the controller. Must outlive it.
    ComponentHandler componentHandler;

    // Index -> stable VST3 ParamID, filled once after the controller is
    // connected. Automation addresses parameters by index; the plugin is
    // always addressed by ID.
    std::vector<ParamID> parameterIds;
    // Result of component->getState() during the state handshake (-1 = not
    // attempted). A failure here would explain a controller that never learns
    // its parameters.
    int componentStateResult{-1};
    // Live MIDI for the next process block. Filled on the audio thread by the
    // mixer's MIDI drain, consumed and cleared by process().
    EventList inputEvents{1024};
    // Pattern notes waiting for the next block, and the notes already sounding
    // that still owe a note off. Audio thread only: the sequencer and process()
    // run in the same callback. Fixed arrays, no allocation.
    struct PendingNote {
        int channel{0};
        int key{60};
        int offset{0};
        int length{0};
        int noteId{0};
        float velocity{1.0f};
    };
    // `remaining` < 0: the note is held until the matching live note off.
    struct SoundingNote {
        int channel{0};
        int key{60};
        int noteId{0};
        int remaining{0};
    };
    static constexpr int kMaxNoteEvents = 256;
    PendingNote pendingNotes[kMaxNoteEvents];
    int pendingCount{0};
    SoundingNote sounding[kMaxNoteEvents];
    int soundingCount{0};
    // A VST3 note is identified by noteId, not just pitch: a plugin that keys
    // its voices by it takes two overlapping notes of the same key for one
    // voice if the id is -1 for both. Never 0 or -1.
    int nextNoteId{1};
    int allocNoteId() {
        const int id = nextNoteId++;
        if (nextNoteId == 0x7fffffff) nextNoteId = 1;
        return id;
    }

    /** Turns pending pattern notes and expiring held notes into VST3 events
     *  for this block, with their sample offsets. */
    void collectNoteEvents(std::uint32_t frames);
    // The plugin's MIDI-CC-to-parameter map, when it publishes one.
    FUnknownPtr<IMidiMapping> midiMapping;
    // Per-note expression support, when the plugin publishes it. The first
    // type's id is cached at load so the audio thread never has to ask.
    FUnknownPtr<INoteExpressionController> noteExpressions;
    int firstExpressionType{-1};
    // Expression values waiting for the next block. Like the parameter moves:
    // a flag plus plain fields, consumed on the audio thread.
    struct PendingExpression {
        std::atomic<bool> set{false};
        int channel{0};
        int key{60};
        int typeId{0};
        int offset{0};
        double value{0.0};
    };
    static constexpr int kMaxPendingExpressions = 64;
    PendingExpression pendingExpressions[kMaxPendingExpressions];
    // Host objects the plugin requested while initializing (LoggingHost).
    int hostRequests{0};
    int hostCreated{0};
    std::string hostRequestCid;
    // Parameter delivery counters: did the pending moves actually reach the
    // processor as IParameterChanges? Read by the control thread, written by
    // the audio thread, hence atomics.
    std::atomic<int> processCalls{0};
    std::atomic<int> changeBlocks{0};
    std::atomic<std::uint32_t> lastChangeId{0};
    std::atomic<int> lastProcessResult{-999};

    std::string name{"plugin"};
    int channels{2};
    double sampleRate{48000.0};
    std::uint32_t maxFrames{1024};
    bool active{false};

    // Everything the audio thread touches, allocated once here.
    std::vector<std::vector<float>> inputStorage;
    std::vector<std::vector<float>> outputStorage;
    std::vector<float*> inputPointers;
    std::vector<float*> outputPointers;
    AudioBusBuffers inputBus{};
    AudioBusBuffers outputBus{};
    ProcessContext context{};
    ParameterChanges changes;
    ParameterChanges emptyChanges;

    // Parameter moves posted from the control thread, picked up by the audio
    // thread at the top of a block. A plain flag plus a small array, because
    // a fader move must not allocate and must not make the control thread
    // wait on the audio thread.
    struct PendingParam {
        std::atomic<bool> set{false};
        int offset{0}; // frames into the block; 0 = at its start
        std::uint32_t id{0};
        double value{0.0};
    };
    static constexpr int kMaxPending = 64;
    PendingParam pending[kMaxPending];

    int32 inputBusCount{0};
    int32 outputBusCount{0};

    void allocate() {
        inputStorage.assign(static_cast<std::size_t>(channels),
                            std::vector<float>(maxFrames, 0.0f));
        outputStorage.assign(static_cast<std::size_t>(channels),
                             std::vector<float>(maxFrames, 0.0f));
        inputPointers.resize(static_cast<std::size_t>(channels));
        outputPointers.resize(static_cast<std::size_t>(channels));
        for (int c = 0; c < channels; ++c) {
            inputPointers[static_cast<std::size_t>(c)] = inputStorage[static_cast<std::size_t>(c)].data();
            outputPointers[static_cast<std::size_t>(c)] = outputStorage[static_cast<std::size_t>(c)].data();
        }
        inputBus.numChannels = channels;
        inputBus.channelBuffers32 = inputPointers.data();
        outputBus.numChannels = channels;
        outputBus.channelBuffers32 = outputPointers.data();

        context.sampleRate = sampleRate;
        context.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kTimeSigValid;
        context.tempo = 120.0;
        context.timeSigNumerator = 4;
        context.timeSigDenominator = 4;

        // Sized once so addParameterData never allocates on the audio
        // thread. The SDK's ParameterChanges grows its queue list on demand,
        // and "on demand" would mean inside process().
        for (int i = 0; i < kMaxPending; ++i) {
            int32 index = 0;
            changes.addParameterData(static_cast<ParamID>(i), index);
        }
        changes.clearQueue();
    }

    bool activate(std::string& error) {
        SpeakerArrangement stereo = SpeakerArr::kStereo;
        inputBusCount = component->getBusCount(kAudio, kInput);
        outputBusCount = component->getBusCount(kAudio, kOutput);
        if (inputBusCount > 0 && outputBusCount > 0) {
            processor->setBusArrangements(&stereo, 1, &stereo, 1);
        }

        ProcessSetup setup{};
        // kRealtime, not kOffline. Plugins genuinely behave differently:
        // anything with lookahead or oversampling picks a cheaper path here,
        // and a few refuse to run at all in the mode they were not told
        // about.
        setup.processMode = kRealtime;
        setup.symbolicSampleSize = kSample32;
        setup.maxSamplesPerBlock = static_cast<int32>(maxFrames);
        setup.sampleRate = sampleRate;
        if (processor->setupProcessing(setup) != kResultOk) {
            error = "the plugin rejected " + std::to_string(static_cast<int>(sampleRate)) +
                    "Hz at " + std::to_string(maxFrames) + " frames";
            return false;
        }

        // Main buses only. A sidechain input activated here would oblige us
        // to hand over a buffer for it every block, for audio we do not have.
        for (int32 bus = 0; bus < inputBusCount; ++bus) {
            component->activateBus(kAudio, kInput, bus, bus == 0);
        }
        for (int32 bus = 0; bus < outputBusCount; ++bus) {
            component->activateBus(kAudio, kOutput, bus, bus == 0);
        }

        if (component->setActive(true) != kResultOk) {
            error = "the plugin refused to activate";
            return false;
        }
        processor->setProcessing(true);
        active = true;
        return true;
    }

    void deactivate() {
        if (!active) return;
        processor->setProcessing(false);
        component->setActive(false);
        active = false;
    }
};

void InProcessVstInsert::Impl::collectNoteEvents(std::uint32_t frames) {
    if (frames == 0) return;

    struct Queued {
        int offset;
        Event event;
    };
    Queued queued[kMaxNoteEvents * 2];
    int queuedCount = 0;

    auto push = [&](int offset, const Event& event) {
        if (queuedCount >= static_cast<int>(sizeof(queued) / sizeof(queued[0]))) return;
        queued[queuedCount].offset = offset;
        queued[queuedCount].event = event;
        ++queuedCount;
    };
    auto makeNoteOff = [](int channel, int key, int offset, int noteId) {
        Event event{};
        event.type = Event::kNoteOffEvent;
        event.sampleOffset = offset;
        event.noteOff.channel = static_cast<int16>(channel & 15);
        event.noteOff.pitch = static_cast<int16>(key & 127);
        event.noteOff.velocity = 0.0f;
        event.noteOff.noteId = noteId;
        event.noteOff.tuning = 0.0f;
        return event;
    };

    // Notes already sounding: release the ones whose gate ends inside this
    // block. A negative remaining is a live note waiting for its own off.
    int kept = 0;
    for (int i = 0; i < soundingCount; ++i) {
        SoundingNote note = sounding[i];
        if (note.remaining < 0) {
            sounding[kept++] = note;
        } else if (note.remaining < static_cast<int>(frames)) {
            push(note.remaining, makeNoteOff(note.channel, note.key, note.remaining, note.noteId));
        } else {
            note.remaining -= static_cast<int>(frames);
            sounding[kept++] = note;
        }
    }
    soundingCount = kept;

    // Notes starting in this block, and their release.
    for (int i = 0; i < pendingCount; ++i) {
        const PendingNote note = pendingNotes[i];
        const int offset = (std::max)(0, (std::min)(note.offset, static_cast<int>(frames) - 1));
        Event event{};
        event.type = Event::kNoteOnEvent;
        event.sampleOffset = offset;
        event.noteOn.channel = static_cast<int16>(note.channel & 15);
        event.noteOn.pitch = static_cast<int16>(note.key & 127);
        event.noteOn.velocity = note.velocity;
        event.noteOn.noteId = note.noteId;
        event.noteOn.tuning = 0.0f;
        event.noteOn.length = note.length;
        push(offset, event);

        if (note.length <= 0) continue;
        const int end = offset + note.length;
        if (end < static_cast<int>(frames)) {
            push(end, makeNoteOff(note.channel, note.key, end, note.noteId));
        } else if (soundingCount < kMaxNoteEvents) {
            sounding[soundingCount++] = {note.channel, note.key, note.noteId, end - static_cast<int>(frames)};
        }
    }
    pendingCount = 0;

    // Per-note expressions: the plugin addresses them by noteId, so it is
    // resolved here against the notes that are actually sounding (the caller
    // knows the key, the audio thread knows the id).
    for (int i = 0; i < kMaxPendingExpressions; ++i) {
        auto& pending = pendingExpressions[i];
        if (!pending.set.load(std::memory_order_acquire)) continue;
        int noteId = -1;
        for (int n = 0; n < soundingCount; ++n) {
            if (sounding[n].channel == pending.channel && sounding[n].key == pending.key) {
                noteId = sounding[n].noteId;
                break;
            }
        }
        if (noteId >= 0) {
            Event event{};
            event.type = Event::kNoteExpressionValueEvent;
            event.sampleOffset = (std::max)(0, (std::min)(pending.offset, static_cast<int>(frames) - 1));
            event.noteExpressionValue.typeId = static_cast<NoteExpressionTypeID>(pending.typeId);
            event.noteExpressionValue.noteId = noteId;
            event.noteExpressionValue.value = pending.value;
            push(event.sampleOffset, event);
        }
        pending.set.store(false, std::memory_order_release);
    }

    // A plugin expects events in time order; insertion sort on a small array.
    for (int i = 1; i < queuedCount; ++i) {
        const Queued key = queued[i];
        int j = i - 1;
        while (j >= 0 && queued[j].offset > key.offset) {
            queued[j + 1] = queued[j];
            --j;
        }
        queued[j + 1] = key;
    }

    for (int i = 0; i < queuedCount; ++i) inputEvents.addEvent(queued[i].event);
}

namespace {

std::string toHex(const void* data, std::size_t size) {
    static const char* digits = "0123456789abcdef";
    const auto* bytes = static_cast<const unsigned char*>(data);
    std::string text;
    text.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        text.push_back(digits[bytes[i] >> 4]);
        text.push_back(digits[bytes[i] & 0x0f]);
    }
    return text;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool fromHex(const std::string& text, std::vector<unsigned char>& out) {
    if (text.size() % 2 != 0) return false;
    out.clear();
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const int high = hexDigit(text[i]);
        const int low = hexDigit(text[i + 1]);
        if (high < 0 || low < 0) return false;
        out.push_back(static_cast<unsigned char>((high << 4) | low));
    }
    return true;
}

// Little-endian size prefix, so a state is self-describing.
void appendSize(std::string& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((value >> (i * 8)) & 0xff));
}

std::uint32_t readSize(const std::vector<unsigned char>& data, std::size_t at) {
    return static_cast<std::uint32_t>(data[at]) |
           (static_cast<std::uint32_t>(data[at + 1]) << 8) |
           (static_cast<std::uint32_t>(data[at + 2]) << 16) |
           (static_cast<std::uint32_t>(data[at + 3]) << 24);
}

} // namespace

InProcessVstInsert::InProcessVstInsert() : impl_(std::make_unique<Impl>()) {}

InProcessVstInsert::~InProcessVstInsert() {
    if (impl_) impl_->deactivate();
}

std::unique_ptr<VstInsert> InProcessVstInsert::load(const std::string& path, double sampleRate,
                                           std::uint32_t maxFrames, std::string& error) {
    // A COM apartment on this thread before the plugin's DLL is loaded, not
    // after. Serum 2 loads and reports itself perfectly either way and then
    // faults inside the editor when this comes afterwards - a day was spent
    // on that once already, in the standalone host.
    OleInitialize(nullptr);

    std::unique_ptr<InProcessVstInsert> insert(new InProcessVstInsert());
    auto& impl = *insert->impl_;
    impl.sampleRate = sampleRate > 0 ? sampleRate : 48000.0;
    impl.maxFrames = (std::max)(maxFrames, 64u);

    impl.module = VST3::Hosting::Module::create(path, error);
    if (!impl.module) return nullptr;

    auto factory = impl.module->getFactory();
    for (auto& classInfo : factory.classInfos()) {
        if (classInfo.category() != kVstAudioEffectClass) continue;
        impl.name = classInfo.name();

        // PlugProvider rather than wiring this by hand: a component and its
        // controller have to be connected through IConnectionPoint and the
        // component's state passed across before a plugin reports any
        // parameters at all. Done manually, every plugin tested came back
        // with an empty parameter list.
        loggingHost()->reset();
        impl.provider = owned(new PlugProvider(factory, classInfo, true));
        if (!impl.provider->initialize()) {
            error = "plugin initialisation failed";
            return nullptr;
        }
        impl.hostRequests = loggingHost()->requests();
        impl.hostCreated = loggingHost()->created();
        impl.hostRequestCid = loggingHost()->requestCid();
        impl.component = impl.provider->getComponentPtr();
        impl.controller = impl.provider->getControllerPtr();
        // Some plugins implement the edit controller on the component itself,
        // and PlugProvider then hands back no separate controller.
        if (!impl.controller && impl.component) {
            impl.controller = FUnknownPtr<IEditController>(impl.component);
        }
        if (impl.controller) {
            // The contract: a controller gets a component handler before it is
            // asked anything. Some plugins refuse to build their parameter list
            // without one.
            impl.controller->setComponentHandler(&impl.componentHandler);
            impl.midiMapping = FUnknownPtr<IMidiMapping>(impl.controller);
        }
        if (!impl.midiMapping && impl.component) {
            impl.midiMapping = FUnknownPtr<IMidiMapping>(impl.component);
        }
        if (impl.controller) {
            impl.noteExpressions = FUnknownPtr<INoteExpressionController>(impl.controller);
        }
        if (!impl.noteExpressions && impl.component) {
            impl.noteExpressions = FUnknownPtr<INoteExpressionController>(impl.component);
        }
        if (impl.noteExpressions) {
            NoteExpressionTypeInfo info{};
            if (impl.noteExpressions->getNoteExpressionInfo(0, 0, 0, info) == kResultOk) {
                impl.firstExpressionType = static_cast<int>(info.typeId);
            }
        }
        if (!impl.component) {
            error = "plugin exposes no component";
            return nullptr;
        }
        impl.processor = FUnknownPtr<IAudioProcessor>(impl.component);
        if (!impl.processor) {
            error = "plugin exposes no audio processor";
            return nullptr;
        }

        impl.allocate();

        // The component's state goes to the controller BEFORE activation -
        // the host order the VST3 lifecycle expects. Many plugins build their
        // parameter list here, and doing it after setActive was too late.
        if (impl.controller && impl.component) {
            MemoryStream state;
            impl.componentStateResult = static_cast<int>(impl.component->getState(&state));
            if (impl.componentStateResult == kResultOk) {
                state.seek(0, IBStream::kIBSeekSet, nullptr);
                impl.controller->setComponentState(&state);
            }
        }

        if (!impl.activate(error)) return nullptr;

        // The parameter map: index -> stable ParamID. Built once, on the
        // control thread, from the controller that is now connected.
        // Enumerated with getParameterInfo rather than getParameterCount:
        // every real plugin tested returned a count of 0, and the info call is
        // the one that carries the data. It currently returns nothing either,
        // which is recorded in docs/VST3_PARAMETER_AUTOMATION.md - the map is
        // correctly empty rather than full of invented parameters.
        if (impl.controller) {
            for (int32 i = 0; i < 1024; ++i) {
                ParameterInfo info{};
                if (impl.controller->getParameterInfo(i, info) != kResultOk) break;
                impl.parameterIds.push_back(info.id);
            }
        }
        error.clear();
        return insert;
    }

    error = "no audio effect class in " + path;
    return nullptr;
}

void InProcessVstInsert::reset(double sampleRate, std::uint32_t maxFrames) {
    auto& impl = *impl_;
    if (impl.sampleRate == sampleRate && impl.maxFrames == maxFrames) return;
    impl.deactivate();
    impl.sampleRate = sampleRate;
    impl.maxFrames = (std::max)(maxFrames, 64u);
    impl.allocate();
    std::string error;
    impl.activate(error);
}

const char* InProcessVstInsert::name() const { return impl_->name.c_str(); }

int InProcessVstInsert::latencySamples() const {
    return impl_->processor ? static_cast<int>(impl_->processor->getLatencySamples()) : 0;
}

void InProcessVstInsert::setParameter(std::uint32_t id, double normalised) {
    setParameterAt(id, normalised, 0);
}

void InProcessVstInsert::setParameterAt(std::uint32_t id, double normalised, int sampleOffset) {
    auto& impl = *impl_;
    // First free slot wins. Dropping a move when 64 are already queued for
    // one block is the right failure: the next block takes it, and a human
    // hand cannot tell.
    for (int i = 0; i < Impl::kMaxPending; ++i) {
        bool expected = false;
        if (impl.pending[i].set.compare_exchange_strong(expected, false)) {
            impl.pending[i].id = id;
            impl.pending[i].value = normalised;
            impl.pending[i].offset = sampleOffset;
            impl.pending[i].set.store(true, std::memory_order_release);
            break;
        }
    }
    // The plugin's own UI reads the controller, so it has to be told too or
    // the knob on screen will not move with the automation.
    if (impl.controller) {
        impl.controller->setParamNormalized(static_cast<ParamID>(id), normalised);
    }
}

void InProcessVstInsert::setParameter(int index, float value) {
    setParameterAt(index, value, 0);
}

void InProcessVstInsert::setParameterAt(int index, float value, int sampleOffset) {
    auto& impl = *impl_;
    if (index < 0 || static_cast<std::size_t>(index) >= impl.parameterIds.size()) return;
    setParameterAt(static_cast<std::uint32_t>(impl.parameterIds[static_cast<std::size_t>(index)]),
                   static_cast<double>(value), sampleOffset);
}

void InProcessVstInsert::noteOn(int channel, int key, float velocity) {
    auto& impl = *impl_;
    const int noteId = impl.allocNoteId();
    Event event{};
    event.type = Event::kNoteOnEvent;
    event.noteOn.channel = static_cast<int16>(channel & 15);
    event.noteOn.pitch = static_cast<int16>(key & 127);
    event.noteOn.velocity = velocity;
    event.noteOn.noteId = noteId;
    event.noteOn.tuning = 0.0f;
    event.noteOn.length = 0;
    impl.inputEvents.addEvent(event);
    // Held until its own note off arrives; the id is what matches them.
    if (impl.soundingCount < Impl::kMaxNoteEvents) {
        impl.sounding[impl.soundingCount++] = {channel, key, noteId, -1};
    }
}

void InProcessVstInsert::noteOff(int channel, int key) {
    auto& impl = *impl_;
    int noteId = -1;
    for (int i = 0; i < impl.soundingCount; ++i) {
        auto& note = impl.sounding[i];
        if (note.remaining >= 0 || note.channel != channel || note.key != key) continue;
        noteId = note.noteId;
        for (int j = i; j + 1 < impl.soundingCount; ++j) impl.sounding[j] = impl.sounding[j + 1];
        --impl.soundingCount;
        break;
    }
    Event event{};
    event.type = Event::kNoteOffEvent;
    event.sampleOffset = 0;
    event.noteOff.channel = static_cast<int16>(channel & 15);
    event.noteOff.pitch = static_cast<int16>(key & 127);
    event.noteOff.velocity = 0.0f;
    event.noteOff.noteId = noteId;
    event.noteOff.tuning = 0.0f;
    impl.inputEvents.addEvent(event);
}

void InProcessVstInsert::noteOnAt(int channel, int key, float velocity, int sampleOffset, int lengthFrames) {
    auto& impl = *impl_;
    if (impl.pendingCount >= Impl::kMaxNoteEvents) return;
    impl.pendingNotes[impl.pendingCount++] =
        {channel, key, sampleOffset, lengthFrames, impl.allocNoteId(), velocity};
}

void InProcessVstInsert::controlChange(int channel, int controller, float value) {
    auto& impl = *impl_;
    if (!impl.midiMapping) return;
    ParamID id = 0;
    if (impl.midiMapping->getMidiControllerAssignment(
            0, static_cast<int16>(channel & 15),
            static_cast<CtrlNumber>(controller), id) != kResultOk) {
        return;
    }
    // MidiEvent values are already normalised 0..1, like VST3 parameters.
    setParameter(static_cast<std::uint32_t>(id), static_cast<double>(value));
}

int InProcessVstInsert::expressionCount() const {
    auto& impl = *impl_;
    return impl.noteExpressions ? impl.noteExpressions->getNoteExpressionCount(0, 0) : -1;
}

bool InProcessVstInsert::expressionInfo(int index, int& typeId, std::string& title, double& minimum,
                               double& maximum, double& defaultValue) const {
    auto& impl = *impl_;
    if (!impl.noteExpressions) return false;
    NoteExpressionTypeInfo info{};
    if (impl.noteExpressions->getNoteExpressionInfo(0, 0, index, info) != kResultOk) return false;
    typeId = static_cast<int>(info.typeId);
    // Titles are ASCII in practice; UTF-16 code units above ASCII are dropped.
    title.clear();
    for (int i = 0; i < 128 && info.title[i] != 0; ++i) {
        title.push_back(static_cast<char>(info.title[i]));
    }
    minimum = info.valueDesc.minimum;
    maximum = info.valueDesc.maximum;
    defaultValue = info.valueDesc.defaultValue;
    return true;
}

void InProcessVstInsert::noteExpression(int channel, int key, int typeId, double value, int sampleOffset) {
    auto& impl = *impl_;
    // The product model stores one value per note, not a type: -1 means the
    // plugin's first supported expression (cached at load, not queried here).
    const int resolved = typeId < 0 ? impl.firstExpressionType : typeId;
    if (resolved < 0) return;
    for (int i = 0; i < Impl::kMaxPendingExpressions; ++i) {
        bool expected = false;
        if (impl.pendingExpressions[i].set.compare_exchange_strong(expected, false)) {
            impl.pendingExpressions[i].channel = channel;
            impl.pendingExpressions[i].key = key;
            impl.pendingExpressions[i].typeId = resolved;
            impl.pendingExpressions[i].offset = sampleOffset;
            impl.pendingExpressions[i].value = value;
            impl.pendingExpressions[i].set.store(true, std::memory_order_release);
            break;
        }
    }
}

int InProcessVstInsert::parameterCount() const {
    return static_cast<int>(impl_->parameterIds.size());
}

int InProcessVstInsert::controllerParameterCount() const {
    auto& impl = *impl_;
    return impl.controller ? static_cast<int>(impl.controller->getParameterCount()) : -1;
}

double InProcessVstInsert::parameterValueById(std::uint32_t id) const {
    auto& impl = *impl_;
    return impl.controller ? impl.controller->getParamNormalized(static_cast<ParamID>(id)) : -1.0;
}

std::string InProcessVstInsert::vtableModule() const {
#if defined(_WIN32)
    auto& impl = *impl_;
    if (!impl.controller) return {};
    void** vtable = *reinterpret_cast<void***>(impl.controller.get());
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(vtable), &module) || module == nullptr) {
        return "unknown";
    }
    wchar_t path[MAX_PATH]{};
    if (GetModuleFileNameW(module, path, MAX_PATH) == 0) return "unknown";
    std::wstring wide(path);
    // The path is ASCII in practice; keep the tail so the answer is readable.
    std::string text(wide.begin(), wide.end());
    const std::size_t slash = text.find_last_of("\\/");
    return slash == std::string::npos ? text : text.substr(slash + 1);
#else
    return {};
#endif
}

std::string InProcessVstInsert::vtableEntry(int index) const {
#if defined(_WIN32)
    auto& impl = *impl_;
    if (!impl.controller || index < 0) return {};
    void** vtable = *reinterpret_cast<void***>(impl.controller.get());
    void* entry = vtable[index];
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(entry), &module) || module == nullptr) {
        return "unknown";
    }
    wchar_t path[MAX_PATH]{};
    if (GetModuleFileNameW(module, path, MAX_PATH) == 0) return "unknown";
    std::wstring wide(path);
    std::string text(wide.begin(), wide.end());
    const std::size_t slash = text.find_last_of("\\/");
    const std::string name = slash == std::string::npos ? text : text.substr(slash + 1);
    const auto offset = reinterpret_cast<std::uintptr_t>(entry) - reinterpret_cast<std::uintptr_t>(module);
    char hex[32];
    std::snprintf(hex, sizeof(hex), "+0x%llx", static_cast<unsigned long long>(offset));
    return name + hex;
#else
    (void) index;
    return {};
#endif
}

int InProcessVstInsert::componentStateResult() const {
    return impl_->componentStateResult;
}

int InProcessVstInsert::hostRequests() const { return impl_->hostRequests; }
int InProcessVstInsert::hostCreated() const { return impl_->hostCreated; }
std::string InProcessVstInsert::hostRequestCid() const { return impl_->hostRequestCid; }
int InProcessVstInsert::processCalls() const { return impl_->processCalls.load(); }
int InProcessVstInsert::changeBlocks() const { return impl_->changeBlocks.load(); }
int InProcessVstInsert::lastChangeId() const { return static_cast<int>(impl_->lastChangeId.load()); }
int InProcessVstInsert::lastProcessResult() const { return impl_->lastProcessResult.load(); }

int InProcessVstInsert::unitCount() const {
    auto& impl = *impl_;
    FUnknownPtr<IUnitInfo> units(impl.controller);
    if (!units) return -1;
    return static_cast<int>(units->getUnitCount());
}

int InProcessVstInsert::programListCount() const {
    auto& impl = *impl_;
    FUnknownPtr<IUnitInfo> units(impl.controller);
    if (!units) return -1;
    return static_cast<int>(units->getProgramListCount());
}

int InProcessVstInsert::componentParameterCount() const {    auto& impl = *impl_;
    if (!impl.component) return -1;
    FUnknownPtr<IEditController> fromComponent(impl.component);
    return fromComponent ? static_cast<int>(fromComponent->getParameterCount()) : -1;
}

std::uint32_t InProcessVstInsert::parameterId(int index) const {
    auto& impl = *impl_;
    if (index < 0 || static_cast<std::size_t>(index) >= impl.parameterIds.size()) return 0;
    return static_cast<std::uint32_t>(impl.parameterIds[static_cast<std::size_t>(index)]);
}

std::string InProcessVstInsert::parameterName(int index) const {
    auto& impl = *impl_;
    if (!impl.controller || index < 0 || static_cast<std::size_t>(index) >= impl.parameterIds.size()) return {};
    const ParamID wanted = impl.parameterIds[static_cast<std::size_t>(index)];
    for (int32 i = 0; i < impl.controller->getParameterCount(); ++i) {
        ParameterInfo info{};
        if (impl.controller->getParameterInfo(i, info) != kResultOk) continue;
        if (info.id == wanted) {
            // Parameter titles are UTF-16 (String128). Convert the BMP
            // directly: pulling the SDK's String class into this file would
            // mean another header for one line.
            std::string utf8;
            const auto* text = reinterpret_cast<const char16_t*>(info.title);
            for (int k = 0; k < 128 && text[k] != 0; ++k) {
                const std::uint32_t code = text[k];
                if (code < 0x80) {
                    utf8.push_back(static_cast<char>(code));
                } else if (code < 0x800) {
                    utf8.push_back(static_cast<char>(0xC0 | (code >> 6)));
                    utf8.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                } else {
                    utf8.push_back(static_cast<char>(0xE0 | (code >> 12)));
                    utf8.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                    utf8.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
            }
            return utf8;
        }
    }
    return {};
}

float InProcessVstInsert::parameterValue(int index) const {
    auto& impl = *impl_;
    if (!impl.controller || index < 0 || static_cast<std::size_t>(index) >= impl.parameterIds.size()) return 0.0f;
    return static_cast<float>(impl.controller->getParamNormalized(impl.parameterIds[static_cast<std::size_t>(index)]));
}

std::string InProcessVstInsert::getState() {
    auto& impl = *impl_;
    // Either half may refuse: a single-component plugin often answers one of
    // the two getState calls with kNotImplemented. Whatever exists is saved.
    MemoryStream componentState;
    const bool hasComponent =
        impl.component && impl.component->getState(&componentState) == kResultOk;
    MemoryStream controllerState;
    const bool hasController =
        impl.controller && impl.controller->getState(&controllerState) == kResultOk;
    if (!hasComponent && !hasController) return {};

    std::string blob;
    appendSize(blob, hasComponent ? static_cast<std::uint32_t>(componentState.getSize()) : 0);
    if (hasComponent) blob.append(componentState.getData(), componentState.getSize());
    appendSize(blob, hasController ? static_cast<std::uint32_t>(controllerState.getSize()) : 0);
    if (hasController) blob.append(controllerState.getData(), controllerState.getSize());
    return toHex(blob.data(), blob.size());
}

bool InProcessVstInsert::setState(const std::string& hex) {
    auto& impl = *impl_;
    std::vector<unsigned char> bytes;
    if (!fromHex(hex, bytes) || bytes.size() < 8) return false;
    const std::uint32_t componentSize = readSize(bytes, 0);
    if (bytes.size() < 8 + static_cast<std::size_t>(componentSize)) return false;
    const std::uint32_t controllerSize = readSize(bytes, 4 + static_cast<std::size_t>(componentSize));
    if (bytes.size() < 8 + static_cast<std::size_t>(componentSize) + controllerSize) return false;

    // Layout: [u32 component size][component][u32 controller size][controller]
    char* componentData = reinterpret_cast<char*>(bytes.data() + 4);
    bool applied = false;
    if (componentSize > 0 && impl.component) {
        MemoryStream stream(componentData, componentSize);
        applied = impl.component->setState(&stream) == kResultOk || applied;
    }
    // A split controller learns the component's settings through
    // setComponentState, then restores its own state. A single-component
    // plugin must skip setComponentState: it is the same object, and its
    // component state is not what that call expects.
    if (impl.controller) {
        const bool split = static_cast<const void*>(impl.controller.get()) !=
                           static_cast<const void*>(impl.component.get());
        if (componentSize > 0 && split) {
            MemoryStream componentStream(componentData, componentSize);
            applied = impl.controller->setComponentState(&componentStream) == kResultOk || applied;
        }
        if (controllerSize > 0) {
            MemoryStream controllerStream(componentData + componentSize, controllerSize);
            applied = impl.controller->setState(&controllerStream) == kResultOk || applied;
        }
    }
    return applied;
}

void InProcessVstInsert::process(float* const* channels, int channelCount, std::uint32_t frames) {    auto& impl = *impl_;
    if (!impl.active || impl.processor == nullptr) return;
    impl.processCalls.fetch_add(1, std::memory_order_relaxed);
    if (frames > impl.maxFrames) frames = impl.maxFrames;

    const int useChannels = (std::min)(channelCount, impl.channels);
    for (int c = 0; c < useChannels; ++c) {
        std::memcpy(impl.inputPointers[static_cast<std::size_t>(c)], channels[c],
                    sizeof(float) * frames);
    }

    // Parameter moves that arrived since the last block.
    impl.changes.clearQueue();
    bool haveChanges = false;
    for (int i = 0; i < Impl::kMaxPending; ++i) {
        if (!impl.pending[i].set.load(std::memory_order_acquire)) continue;
        int32 queueIndex = 0;
        if (auto* queue = impl.changes.addParameterData(
                static_cast<ParamID>(impl.pending[i].id), queueIndex)) {
            int32 pointIndex = 0;
            const int offset = (std::max)(0, (std::min)(impl.pending[i].offset, static_cast<int>(frames) - 1));
            queue->addPoint(offset, impl.pending[i].value, pointIndex);
            haveChanges = true;
            impl.lastChangeId.store(impl.pending[i].id, std::memory_order_relaxed);
        }
        impl.pending[i].set.store(false, std::memory_order_release);
    }
    if (haveChanges) impl.changeBlocks.fetch_add(1, std::memory_order_relaxed);

    // Pattern notes and the releases of held ones, in time order.
    impl.collectNoteEvents(frames);

    ProcessData data{};
    data.processMode = kRealtime;
    data.symbolicSampleSize = kSample32;
    data.numSamples = static_cast<int32>(frames);
    data.numInputs = impl.inputBusCount > 0 ? 1 : 0;
    data.numOutputs = impl.outputBusCount > 0 ? 1 : 0;
    data.inputs = data.numInputs ? &impl.inputBus : nullptr;
    data.outputs = data.numOutputs ? &impl.outputBus : nullptr;
    data.processContext = &impl.context;
    data.inputParameterChanges = haveChanges ? &impl.changes : &impl.emptyChanges;
    data.inputEvents = &impl.inputEvents;

    const tresult processResult = impl.processor->process(data);
    impl.lastProcessResult.store(static_cast<int>(processResult), std::memory_order_relaxed);
    // The plugin has had its chance at this block's events; the next block
    // starts empty whatever the result.
    impl.inputEvents.clear();
    if (processResult != kResultOk) return;

    for (int c = 0; c < useChannels; ++c) {
        std::memcpy(channels[c], impl.outputPointers[static_cast<std::size_t>(c)],
                    sizeof(float) * frames);
    }

    impl.context.projectTimeSamples += static_cast<TSamples>(frames);
    impl.context.continousTimeSamples += static_cast<TSamples>(frames);
}

std::unique_ptr<VstInsert> VstInsert::loadInProcess(const std::string& path, double sampleRate,
                                                    std::uint32_t maxFrames, std::string& error) {
    return InProcessVstInsert::load(path, sampleRate, maxFrames, error);
}

}  // namespace cashout
