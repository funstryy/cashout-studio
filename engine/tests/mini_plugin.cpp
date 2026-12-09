// A minimal VST3 test plugin, built only for host tests.
//
// It exists to answer one question: does Cashout's VST3 host see parameters
// from a plugin built with the *same* MinGW/clang toolchain? If it does, the
// zero-parameter result with commercial plugins is an ABI boundary issue; if
// it does not, the host's provider setup is wrong.
//
// Stereo pass-through with one automatable gain parameter. No editor.
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstparameters.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstnoteexpression.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/vstspeaker.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

// Hosting tests set CASHOUT_MINI_LOG to a file and read it back: what the
// plugin actually received, not what the host thinks it sent. Empty means no
// logging, so an ordinary automation run is unaffected.
std::string logPath;

void logLine(const std::string& line) {
    if (logPath.empty()) return;
    std::ofstream out(logPath, std::ios::app);
    out << line << '\n';
}

class MiniProcessor final : public SingleComponentEffect, public IMidiMapping,
                            public INoteExpressionController {
public:
    static constexpr NoteExpressionTypeID kGainModId = kCustomStart + 1;

    static FUnknown* createInstance(void*) { return static_cast<IAudioProcessor*>(new MiniProcessor()); }

    tresult PLUGIN_API initialize(FUnknown* context) override {
        tresult result = SingleComponentEffect::initialize(context);
        if (result != kResultOk) return result;
        addAudioInput(USTRING("Stereo In"), SpeakerArr::kStereo);
        addAudioOutput(USTRING("Stereo Out"), SpeakerArr::kStereo);
        parameters.addParameter(USTRING("Gain"), USTRING("%"), 0, 1.0, ParameterInfo::kCanAutomate, 0);
        if (const char* path = std::getenv("CASHOUT_MINI_LOG")) logPath = path;
        return kResultOk;
    }

    // IMidiMapping is a separate interface from IEditController, so the base
    // class's queryInterface does not know it.
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
        if (FUnknownPrivate::iidEqual(iid, IMidiMapping::iid)) {
            *obj = static_cast<IMidiMapping*>(this);
            addRef();
            return kResultOk;
        }
        if (FUnknownPrivate::iidEqual(iid, INoteExpressionController::iid)) {
            *obj = static_cast<INoteExpressionController*>(this);
            addRef();
            return kResultOk;
        }
        return SingleComponentEffect::queryInterface(iid, obj);
    }

    // One per-note expression, so the host's enumeration and delivery have
    // something real to talk to.
    int32 PLUGIN_API getNoteExpressionCount(int32 busIndex, int16 channel) override {
        (void) channel;
        return busIndex == 0 ? 1 : 0;
    }

    tresult PLUGIN_API getNoteExpressionInfo(int32 busIndex, int16 channel,
                                            int32 noteExpressionIndex,
                                            NoteExpressionTypeInfo& info) override {
        (void) channel;
        if (busIndex != 0 || noteExpressionIndex != 0) return kResultFalse;
        info = NoteExpressionTypeInfo{};
        info.typeId = kGainModId;
        UString(info.title, 128).assign(USTRING("Gain mod"));
        UString(info.shortTitle, 128).assign(USTRING("Gain"));
        UString(info.units, 128).assign(USTRING("%"));
        info.unitId = -1;
        info.valueDesc.defaultValue = 0.5;
        info.valueDesc.minimum = 0.0;
        info.valueDesc.maximum = 1.0;
        info.valueDesc.stepCount = 0;
        info.associatedParameterId = kNoParamId;
        info.flags = NoteExpressionTypeInfo::kIsBipolar;
        return kResultOk;
    }

    tresult PLUGIN_API getNoteExpressionStringByValue(int32, int16, NoteExpressionTypeID,
                                                     NoteExpressionValue, String128) override {
        return kResultFalse;
    }

    tresult PLUGIN_API getNoteExpressionValueByString(int32, int16, NoteExpressionTypeID,
                                                     const TChar*, NoteExpressionValue&) override {
        return kResultFalse;
    }

    // Mod wheel drives the Gain parameter: the host turns CC1 into a
    // parameter change instead of a raw MIDI event, which is the VST3 way.
    tresult PLUGIN_API getMidiControllerAssignment(int32 busIndex, int16 channel,
                                                  CtrlNumber midiControllerNumber,
                                                  ParamID& id) override {
        (void) channel;
        if (busIndex != 0 || midiControllerNumber != kCtrlModWheel) return kResultFalse;
        id = 0;
        return kResultOk;
    }

    // A real state, so the host's save/restore path can be tested: the Gain
    // value as a double. (The SDK defaults answer kNotImplemented.)
    tresult PLUGIN_API getState(IBStream* state) override {
        if (state == nullptr) return kResultFalse;
        const double value = parameters.getParameterCount() > 0
            ? parameters.getParameter(0)->getNormalized()
            : 1.0;
        logLine("getState value " + std::to_string(value));
        int32 written = 0;
        if (state->write(const_cast<double*>(&value), sizeof(value), &written) != kResultOk) {
            return kResultFalse;
        }
        return written == sizeof(value) ? kResultOk : kResultFalse;
    }

    tresult PLUGIN_API setState(IBStream* state) override {
        if (state == nullptr) return kResultFalse;
        double value = 1.0;
        int32 read = 0;
        if (state->read(&value, sizeof(value), &read) != kResultOk || read != sizeof(value)) {
            return kResultFalse;
        }
        logLine("setState value " + std::to_string(value));
        if (parameters.getParameterCount() > 0) parameters.getParameter(0)->setNormalized(value);
        return kResultOk;
    }

    tresult PLUGIN_API process(ProcessData& data) override {
        if (data.inputEvents) {
            const int32 count = data.inputEvents->getEventCount();
            for (int32 i = 0; i < count; ++i) {
                Event event{};
                if (data.inputEvents->getEvent(i, event) != kResultOk) continue;
                if (event.type == Event::kNoteOnEvent) {
                    logLine("noteOn " + std::to_string(event.noteOn.pitch) + " " +
                            std::to_string(event.noteOn.velocity) + " " +
                            std::to_string(event.noteOn.channel) + " @" +
                            std::to_string(event.sampleOffset) + " id " +
                            std::to_string(event.noteOn.noteId));
                } else if (event.type == Event::kNoteOffEvent) {
                    logLine("noteOff " + std::to_string(event.noteOff.pitch) + " " +
                            std::to_string(event.noteOff.channel) + " @" +
                            std::to_string(event.sampleOffset) + " id " +
                            std::to_string(event.noteOff.noteId));
                } else if (event.type == Event::kNoteExpressionValueEvent) {
                    logLine("expr " + std::to_string(event.noteExpressionValue.typeId) + " " +
                            std::to_string(event.noteExpressionValue.noteId) + " " +
                            std::to_string(event.noteExpressionValue.value) + " @" +
                            std::to_string(event.sampleOffset));
                } else {
                    logLine("event " + std::to_string(event.type) + " @" +
                            std::to_string(event.sampleOffset));
                }
            }
        }
        if (data.inputParameterChanges) {
            const int32 count = data.inputParameterChanges->getParameterCount();
            for (int32 i = 0; i < count; ++i) {
                IParamValueQueue* queue = data.inputParameterChanges->getParameterData(i);
                if (!queue) continue;
                int32 offset = 0;
                ParamValue value = 0;
                for (int32 j = 0; j < queue->getPointCount(); ++j) {
                    if (queue->getPoint(j, offset, value) != kResultOk) continue;
                    logLine("param " + std::to_string(queue->getParameterId()) + " " +
                            std::to_string(value) + " @" + std::to_string(offset));
                }
            }
        }

        float gain = 1.0f;
        if (parameters.getParameterCount() > 0) {
            gain = static_cast<float>(parameters.getParameter(0)->getNormalized());
        }
        if (data.numInputs == 0 || data.numOutputs == 0) return kResultOk;
        const int32 channels = std::min(data.inputs[0].numChannels, data.outputs[0].numChannels);
        for (int32 c = 0; c < channels; ++c) {
            const float* in = data.inputs[0].channelBuffers32[c];
            float* out = data.outputs[0].channelBuffers32[c];
            for (uint32 i = 0; i < data.numSamples; ++i) out[i] = in[i] * gain;
        }
        return kResultOk;
    }

    OBJ_METHODS(MiniProcessor, SingleComponentEffect)
    REFCOUNT_METHODS(SingleComponentEffect)
};

FUID miniCid(0xABCDEF01, 0x23456789, 0xABCDEF01, 0x23456789);

} // namespace

BEGIN_FACTORY_DEF("Cashout Studio", "https://github.com/funstryy/cashout-studio", "mailto:dev@cashout.local")
    DEF_CLASS2(INLINE_UID_FROM_FUID(miniCid),
               PClassInfo::kManyInstances,
               kVstAudioEffectClass,
               "Cashout Mini Test",
               Vst::kDistributable,
               Vst::PlugType::kFx,
               "1.0.0",
               kVstVersionString,
               MiniProcessor::createInstance)
END_FACTORY
