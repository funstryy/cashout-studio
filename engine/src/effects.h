// Native effects: Cashout's own processors in the mixer's insert slots.
//
// They implement the same InsertProcessor interface as the VST3 bridge, so
// the mixer does not care which is in a slot. Created on the control thread
// by the registry, configured by commands, and never allocated in the audio
// callback.
#pragma once

#include "mixer.h"

namespace cashout {

enum class NativeEffectKind : int {
    Eq = 0,
    Compressor = 1,
    Limiter = 2,
    Reverb = 3,
    Delay = 4,
    Filter = 5,
    Distortion = 6,
    Chorus = 7,
    Stereo = 8,
};

struct NativeEffectDescriptor {
    NativeEffectKind kind;
    const char* id;
    const char* name;
    int paramCount;
    const char* const* paramNames;
    const char* const* paramUnits;
};

const NativeEffectDescriptor* nativeEffectCatalog(int& count);

// Control thread only. Allocates its delay lines up front, sized for
// `sampleRate` and `maxFrames`.
InsertProcessor* createNativeEffect(NativeEffectKind kind, double sampleRate, int maxFrames);

} // namespace cashout
