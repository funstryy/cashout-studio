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
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/vstspeaker.h"

#include <algorithm>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

class MiniProcessor final : public SingleComponentEffect {
public:
    static FUnknown* createInstance(void*) { return static_cast<IAudioProcessor*>(new MiniProcessor()); }

    tresult PLUGIN_API initialize(FUnknown* context) override {
        tresult result = SingleComponentEffect::initialize(context);
        if (result != kResultOk) return result;
        addAudioInput(USTRING("Stereo In"), SpeakerArr::kStereo);
        addAudioOutput(USTRING("Stereo Out"), SpeakerArr::kStereo);
        parameters.addParameter(USTRING("Gain"), USTRING("%"), 0, 1.0, ParameterInfo::kCanAutomate, 0);
        return kResultOk;
    }

    tresult PLUGIN_API process(ProcessData& data) override {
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
