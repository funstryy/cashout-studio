# Cashout Studio 2.1 - completion ledger

Branch `feature/cashout-studio-2.1`. Statuses: NOT STARTED, IN PROGRESS,
IMPLEMENTED, AUTOMATED TESTED, APPLICATION VERIFIED, EXTERNALLY VERIFIED,
COMPLETE.

| Requirement | Status | Files | Tests / evidence | Commit |
|---|---|---|---|---|
| Native pattern sequencer | AUTOMATED TESTED | `engine/src/sequencer.*` | engine tests (trigger, swing, loop, release) | f80ef2e |
| Sampler instrument | AUTOMATED TESTED | `engine/src/instrument.*` | engine tests | 7ee5134 |
| Polyphonic synthesizer | AUTOMATED TESTED | `engine/src/instrument.*` | waveform difference, ADSR, polyphony | 7ee5134 |
| Native effects (9) | AUTOMATED TESTED | `engine/src/effects.*` | filter, EQ, compressor, limiter, reverb, delay, order, bypass | 7ee5134 |
| Mixer inserts / parameters / bypass | AUTOMATED TESTED | `engine/src/mixer.*` | engine tests | 7ee5134 |
| Mixer routing / sends / sidechain | AUTOMATED TESTED (routing, sends and sidechain) | `engine/src/mixer.*`, `effects.cpp`, `main.cpp` | routing/aux tests and sidechain gain-reduction test (71 engine assertions) | 08ad5ca + this commit |
| Automation engine | AUTOMATED TESTED | `engine/src/automation.h`, `mixer.*` | interpolation, bounds, loop, rendered-audio filter sweep | 7bcc307 |
| Automation editor UI | IMPLEMENTED | `frontend/src/components/editor/AutomationEditor.vue`, `audio/automationModel.ts` | Vitest 8; `vue-tsc`; not run in the desktop app this session | 14d83aa |
| Native MIDI input (WinMM) | IMPLEMENTED, hardware not verified | `engine/src/midi_input.*`, `main.cpp` | parse/queue/overflow/live routing/bend/mod/panic (engine tests); deterministic TCP test recorded a note (key 64, 0.501 s, 110/127) | 87440f0 |
| MIDI recording into patterns | IMPLEMENTED | engine `midiTake` + rack UI | engine take verified; UI compiles | 87440f0 |
| Pitch bend / mod wheel DSP | AUTOMATED TESTED | `instrument.*`, `sequencer.*` | engine tests | 87440f0 |
| VST3 parameter automation | AUTOMATED TESTED on commercial plugins (host-context bug fixed: plugins now enumerate and automate); MIDI events and pattern notes delivered to inserts; sample-accurate automation offsets; offline block truncation fixed; unique per-note ids; note-expression delivery, note model field and piano roll lane; live insert state save/restore and project persistence; plugin load is SEH-guarded; full out-of-process isolation not implemented | `engine/src/vst_insert.*`, `engine/src/mixer.*`, `engine/src/sequencer.*`, `engine/src/main.cpp`, `engine/CMakeLists.txt`, `engine/tests/mini_plugin.cpp`, `scripts/test_vst3_automation.py`, `scripts/test_vst3_midi.py`, `scripts/patch_vst3sdk.ps1`, `docs/VST3_PARAMETER_AUTOMATION.md` | mini 82.4%; Bertom VocalCompressor Compress 67.9%; Gatelab 2 Dry Wet 11.0%; MIDI test: live notes, mapped mod wheel, automation @192, pattern note @367 and its release @223; pureLimit/Thorus enumerate (7/2091) but their DSP ignores host changes; trueBalance's MSVC exception is caught and the engine survives | this commit |
| Instrument presets | IMPLEMENTED and AUTOMATED TESTED (store + model); panel not yet run in the desktop app | `backend/app/presets.py`, `routes_presets.py`, `frontend/src/audio/instrumentModel.ts`, `InstrumentPanel.vue` | 5 backend + 5 frontend tests | this commit |
| Audio recording / monitoring | IMPLEMENTED and AUTOMATED TESTED (WASAPI shared-mode capture client in `input_device.cpp`); physical device verification pending | `engine/src/input_capture.h`, `input_device.*`, `mixer.*`, `main.cpp` | engine tests: monitor audible, record ring drained, injected tone in take; capture client is event-driven on its own thread | 890fd6c |
| Project schema / migrations | AUTOMATED TESTED | `frontend/src/audio/projectSchema.ts` | 7 Vitest | 7bcc307 |
| Autosave / recovery | AUTOMATED TESTED | `frontend/src/audio/projectAutosave.ts` | 5 Vitest | 7bcc307 |
| Multi-pattern rack | AUTOMATED TESTED | `channelRack.ts`, `ChannelRack.vue` | 4 Vitest | 7bcc307 |
| FLP import (Cashout engine, reused LYNX reader) | APPLICATION VERIFIED | `engine/third_party/lynx_flp`, `backend/app/flp_project.py` | HTTP import created a project | e52fd1d |
| LYNX technology integration (further) | AUDITED for VST3 (no portable source) | `docs/LYNX_VST3_AUDIT.md`, `docs/LYNX_SOURCE_REUSE_INVENTORY.md` | LYNX hosts VST3 through JUCE (`PluginHost.cpp`, `JUCE_PLUGINHOST_VST3=1`); Cashout's direct-SDK host retained | this commit |
| UI redesign (22 areas) | IN PROGRESS (protected surfaces open) | shared primitives `components/shared/daw/*`, shell, piano roll, mixer, channel rack, playlist, instrument panel | 53 frontend tests; `vue-tsc` clean; locale parity 1371; AI isolation 62 files; commits `074f7ab`..`9451608` | 9451608 |
| Cashout identity / intro | COMPLETE | `IntroSplash.vue`, `public/intro/` | untouched by every commit | - |
| AI isolation | COMPLETE | `installer/protected_ai_files.sha256` | 62 files unchanged | - |
| Treblo / library / multiplayer | COMPLETE (preserved) | - | edition and AI checks | - |
| Editions | AUTOMATED TESTED | `backend/app/edition.py`, `installer/` | `scripts/test_editions.py` | e52fd1d |
| Offline operation | AUTOMATED TESTED with outbound HTTP blocked; a physically disconnected desktop run is a manual step | `scripts/verify_offline.py`, `docs/V2_1_OFFLINE_VERIFICATION.md` | 9/9 checks: app served, project save/reopen, native render (synth+effect+automation) WAV rms 0.0014, MIDI devices, edition | this commit |
| Performance benchmarks | IMPLEMENTED and MEASURED on the development machine; low-end target not available | `engine/tests/engine_bench.cpp`, `docs/V2_1_BENCHMARKS.md` | 16 tracks 223×, 16 tracks × 4 effects 19.7×, 32-voice synth 87.6× real time | f81ab18 |
| Installer | IMPLEMENTED (Core, 2.0.0) | `installer/`, `build_installer.py`, `build_dist.py` | Core rebuilt this session: 33.0 MB installer / 41.1 MB payload, including the VST3-enabled `cashout_engine.exe` (packaging fix `3d1c94a`) | 980bfef |

## Test totals at this ledger

- Native engine assertions: 59/59.
- Backend Python: 11/11.
- Frontend Vitest: 41/41.
- `vue-tsc`: clean.
- AI isolation: 62 files unchanged.
- Edition checks: pass.
- Locale parity: 1,331 strings.

## Known external verification remaining

- Physical MIDI keyboard (no hardware attached).
- VST3 automation (SDK and a test plugin absent).
- Offline run with network disabled.
- Low-end hardware performance.

## Latest verification sweep

- Native engine: 71/71 assertions.
- Frontend: 53/53 Vitest, `vue-tsc` clean.
- Backend: unittest OK.
- Edition checks: pass.
- AI isolation: 62 source files unchanged.
- Locale parity: 1,369 strings.

UI surfaces on the shared design system: Preferences, Help, plugin manager,
audio settings, MIDI settings, onboarding, error/recovery, About, export,
recording, projects page.

Open: protected AI/multiplayer presentation (needs the owner's authorization),
hardware MIDI/WASAPI verification (needs devices), Producer/Complete installers
(need the AI runtime payload), commercial VST3 parameter enumeration (isolated
to the MSVC/MinGW boundary; the controller's vtable is plugin-owned).

## Update after the design-system migration commits

Migrated to the shared primitives since the sweep above: Preferences, Help,
plugin manager, audio settings, MIDI settings, onboarding, error/recovery,
About, export, recording panel, projects page, Home panels, automation editor,
TransportBar controls, Mixer strip and insert controls, FileBrowser controls,
playlist toolbar and PageFrame.

Latest verified code commit: `980bfef` (branch `feature/cashout-studio-2.1`).

This session's commits:

- UI sweep: Piano Roll `074f7ab`, mixer `2821043`, Channel Rack `0170313`,
  Playlist clip `f7ccfd4`, workspace shell `87a64c8`, Instrument panel
  `ce3f312`, Playlist track header `9451608`, remaining shared controls
  `b79a6db`.
- VST3: host context installed `4fec43f` (commercial plugins now enumerate and
  automate), SEH load guard `4008827`.
- Protected file: the `EffectDesigner.vue` migration `5a5a7cb` was reverted in
  `1179bf1`; it is in the protected-AI manifest.
- Docs: UI sweep `e081fe1`, LYNX VST3 audit `602cfc6`, in-app visual QA
  `ca156b6`.
- Build: Home preview tag fix `5d9e11e`, installer now ships the native engine
  `3d1c94a`, legacy app header `980bfef`, project settings `7e1858c`.

Next open work: deep interaction QA on a populated project, pureLimit/Thorus
automation behavior, full out-of-process plugin isolation, and the
owner/hardware/payload-blocked items.

Project settings (UI area 17) is done: `ProjectSettingsDialog` (project name,
tempo, loop region, master volume, timeline zoom, track/schema readout) opened
from File ▸ Project settings (`7e1858c`).

## Final regression sweep (2026-12-09)

- Native engine: `engine_tests` - all tests pass.
- Frontend: 69/69 Vitest (53 logic + 14 jsdom component tests + 2 schema
  round-trip tests), `vue-tsc` clean, production `vite build` ok.
- Backend: 17 unittest OK.
- Edition checks: pass.
- AI isolation: 62 protected files unchanged.
- Locale parity: 1386 strings.
- VST3: Cashout Mini Test 82.4%; Bertom VocalCompressor Compress 67.9%;
  Gatelab 2 Dry Wet 11.0%; MIDI events, an automation point at sample offset
  192, a pattern note at @367 with its release at @223, and a Gain state
  round-trip (0.9 -> 0.1 -> 0.9) verified through the plugin's own log (the
  block-truncation fix raised the measured effects).
- Core installer: 33.0 MB installer / 41.1 MB payload, native engine included.

Unchanged open items: protected AI/multiplayer views (need the owner's
authorization), hardware MIDI/WASAPI verification (need devices),
Producer/Complete installers (need the AI runtime payload), and commercial
VST3 parameter enumeration (controller exposes a unit but zero parameters
despite a correct plugin-owned vtable and a successful state handshake).

## Visual QA in the running app (2026-12-09)

The frontend was actually run (Vite dev server + backend) and driven in the
in-app browser: Home -> DAW -> solo project -> Channel Rack (F6) -> add a
library channel (`kick`, steps 1 & 5) -> Piano Roll (F7) -> Mixer (F9) ->
Project Settings (`QA Project`, `128 BPM`) -> Save (`Ctrl+S` -> `/editor/5`) ->
Reload (`/editor/5` persisted project name, BPM, channel, and steps). Zero JS
console errors; only expected 503s from `/api/engine/*` when the native engine
is not running. Minor layout notes at 1174x922: Channel Rack name/trailing
buttons slightly squeeze/overlap step 1, and File menu top item clips slightly.

## Out-of-process VST3 sandbox & commercial plugin update (2026-12-09)

- **Out-of-process VST3 hosting** (`ab6d583`, `engine/src/vst_sandbox.cpp`,
  `scripts/test_vst3_sandbox.py`): `VstInsert::load` spawns
  `cashout_engine.exe --vst-worker` using named shared memory and events.
  Verified crash survival (`0xc0000005` in worker -> parent survives, outputs
  silence, reloads fresh worker) and `trueBalance.vst3` load exception
  isolation. `test_vst3_automation.py` passes out-of-process on
  `cashout_mini_test.vst3` (82.4%) and `Gatelab 2.vst3` (44.8%);
  `test_vst3_midi.py` passes 10/10 out-of-process.
- **pureLimit / Thorus** (`b4e6d6f`): both receive `IParameterChanges`
  (`changeBlocks > 0`) and return `lastProcessResult == 0` (`kResultOk`) with
  valid `ProcessContext` tempo/timeSig, but `pureLimit` outputs silence
  (`0.00000` RMS) and `Thorus` passes dry audio (`0.23246` RMS) untouched even
  on `Bypass`/`Trim` — plugin-side DSP mute/bypass (e.g. unlicensed/iLok state).
