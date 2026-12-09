# Phase 3 checkpoint (native instruments and effects)

Date: 2026-12-09. Branch `feature/cashout-studio-2.1`.

Verified before starting:

- HEAD `e36f61c`; working tree clean.
- `engine_tests.exe`: 11/11 assertions pass (triggering, release, disabled
  channel, mute, swing, loop).
- Frontend: `vue-tsc` clean, Vitest 25/25.
- Backend: unittest 8/8.
- AI isolation: 62 protected source files unchanged.

Existing native foundation:

- `engine/src/sequencer.{h,cpp}`: pattern clock (steps), swing, looping,
  fixed voice pool (256), sampler voices, per-track scratch output.
- `engine/src/mixer.{h,cpp}`: command ring drained on the audio thread,
  track inserts (`InsertProcessor`), master chain, existing VST3 bridge.
- `engine/src/main.cpp`: TCP JSON command surface (`rackChannel`,
  `patternConfig`, `patternNote`, `patternClear`, `rackPlay`, `renderRack`).
- `engine/src/wav.cpp`: WAV read/write used by the offline render.

Gaps this phase closes:

1. Instruments are not an abstraction: sampler voices are hard-coded in the
   sequencer, and there is no synth, registry, state or serialization.
2. No native effect registry: `InsertProcessor` exists, but only VST3 and the
   mastering chain implement it.
3. No parameter or bypass commands for inserts.
4. No tests for oscillators, envelopes, filters, dynamics, time effects,
   chain ordering or state serialization.

Constraints carried forward: audio-thread safety (fixed pools, no allocation
or locks in the callback), one device owner, AI systems untouched.
