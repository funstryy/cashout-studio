# LYNX-SHARE VST3 implementation audit

Reference: `C:\Users\lucyn\Desktop\Cashout Studio 2.0\LYNX-SHARE-main`
(LYNX-SHARE, AGPL-3.0). Product: `Cashout Studio V2.0.0`.

This is the VST3-specific part of `LYNX_SOURCE_REUSE_INVENTORY.md` and
`DAW_INTEGRATION_AUDIT.md`. It answers one question: is there a LYNX VST3
host implementation that can be copied into Cashout's native engine?

## Where LYNX implements VST3

| Area | LYNX source | What it actually is |
|---|---|---|
| VST3 hosting | `src/engine/PluginHost.cpp`, `PluginHost.h` | Built on `juce::AudioPluginInstance` and `juce::AudioPluginFormatManager` (`PluginHost.cpp:52`, `:3261`, `PluginHost::createInstance` at `:4229`) |
| Plugin sandbox | `src/engine/PluginSandbox.cpp/.h` | Out-of-process hosting of `juce::AudioPluginInstance` (`PluginSandbox.h:10`, `:14-17`, `:69-77`) |
| JUCE VST3 host | fetched dependency, patched by `cmake/LynxPatchJuce.cmake` | `juce_audio_processors/format_types/juce_VST3PluginFormat.cpp` and `juce_VST3Common.h` |
| VST3 SDK | bundled with JUCE | not vendored in LYNX's `third_party/` |
| Build | `CMakeLists.txt:598-613` (JUCE via FetchContent, patched), `:929` (`JUCE_PLUGINHOST_VST3=1`), `:931` (ARA) | the app links `juce::juce_audio_processors` |
| Test plugins | `tools/testplugin/*_vst3.cpp` | LYNX's own VST3 test modules |

LYNX does not contain a self-contained VST3 host. Its VST3 code is JUCE code,
and the VST3 SDK underneath it is JUCE's copy. The parts LYNX wrote itself
(`PluginHost`, `PluginSandbox`) are written against JUCE classes throughout.

## What LYNX fixes in JUCE's VST3 host

`cmake/LynxPatchJuce.cmake` patches dozens of real VST3 hosting edge cases.
The ones relevant to a host are:

| Fix | Area | Substance |
|---|---|---|
| 14 (`:59`) | notes | unique noteId per note on/off |
| 18 (`:81`) | notes | fine pitch sent as VST3 note tuning |
| 21 (`:100`) | UI | parameter context-menu items |
| 24 (`:126`) | buses | inactive aux buses passed correctly |
| 25 (`:137`) | MIDI CC | `IMidiMapping` CCs delivered to the controller, not only the processor |
| 26 (`:144`) | notes | noteId kept across on/off |
| 39 (`:252`) | automation | sample-accurate parameter changes instead of once per block |
| 55 (`:959`) | run loop | plugin-held run loop outlives the editor |
| 64 (`:946`) | parameters | compact parameter info |

These are valuable as a checklist. They are patches to JUCE source, so the
code is not portable into a host that does not contain JUCE.

## Cashout today

Cashout hosts VST3 directly on the official SDK
(`engine/src/vst_insert.cpp`: `PlugProvider`, `IComponent`, `IEditController`,
`IAudioProcessor`, `IParameterChanges`), with no JUCE.

- Component/controller connection, setComponentState, activation, parameter
  enumeration by stable `ParamID`, parameter delivery through
  `IParameterChanges`, and state persistence are implemented.
- The host context was missing until this session: `PluginContextFactory` was
  never given one, so every plugin `createInstance` request was refused.
  Installing the SDK `HostApplication` fixed commercial-plugin enumeration
  and automation (`docs/VST3_PARAMETER_AUTOMATION.md`, resolution section).
- Measured with `scripts/test_vst3_automation.py`: Bertom VocalCompressor
  Compress 56.2%, Gatelab 2 Dry Wet 2.2-5.4%, Cashout Mini Test Gain 23.3%.
  pureLimit and Thorus enumerate (7 and 2091 parameters) but their DSP does
  not react to host changes in an offline render.
- Missing by comparison with LYNX's host: MIDI events are not delivered to
  VST3 inserts at all (`vst_insert.cpp` has no `EventList`/`IMidiMapping`),
  automation is per block rather than sample accurate, and there is no
  out-of-process plugin sandbox (only an SEH guard around the load).

## Decision

No LYNX VST3 source is copied. There is no LYNX VST3 host to copy: adopting
it would mean adding JUCE (a second plugin/audio stack, AGPL) to Cashout's
engine, which the root specification forbids ("one coherent engine", "do not
add a second audio engine") and which would not be Cashout-owned technology.
Cashout keeps its SDK-based host and stays independent of LYNX.

Reusable from LYNX: the *documented behaviors* above, as a checklist for
Cashout's own SDK code when those features are implemented. The concrete
missing capabilities are recorded in the completion ledger.
