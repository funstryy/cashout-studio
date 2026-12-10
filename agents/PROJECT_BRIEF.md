# Cashout Studio 2.1 - project brief and handoff

Written 2026-12-09 for the next agent (Antigravity). Everything below was
verified in this workspace; nothing is aspirational unless it says so.

## 1. Where things are

| What | Path |
|---|---|
| Product repository (this tree) | `C:\Users\lucyn\Desktop\Cashout Studio 2.0\Cashout Studio V2.0.0` |
| LYNX-SHARE reference (read-only donor) | `C:\Users\lucyn\Desktop\Cashout Studio 2.0\LYNX-SHARE-main` |
| Backend virtualenv | `C:\Users\lucyn\Desktop\Cashout Studio 2.0\cashout-studio-master\backend\.venv` |
| Root specification | `C:\Users\lucyn\Desktop\Cashout Studio 2.0\AGENTS.md` |
| Second directive set | `C:\Users\lucyn\Desktop\Cashout Studio 2.0\AGENTS2.md` (VST3 directive + full DAW finishing directive) |
| Branch | `feature/cashout-studio-2.1` |
| HEAD when this was written | `ab6d583` (+ uncommitted `lastProcessResult` & `native_engine.py` `build-vst3` path) |

The product is Cashout Studio. LYNX-SHARE is a source donor and design
reference only: never a runtime dependency, never the product identity.

## 2. Product shape

- `frontend/` - Vue 3 + TypeScript + Pinia + vue-i18n + Tailwind v4 (Vite).
  The UI, the project model, the Web Audio playback path.
- `backend/` - FastAPI (Python 3.13) that serves the app, stores the project
  library (SQLite; project data is an opaque JSON blob), and bridges the
  native engine over a loopback socket.
- `engine/` - Cashout's own C++17 native audio engine (`cashout_engine.exe`):
  WASAPI device, mixer, sequencer, instruments, effects, automation, MIDI
  input, VST3 hosting through the official Steinberg SDK.
- `host/` - separate out-of-process plugin host for printing plugins and
  opening their editor windows.
- `installer/` - Inno Setup packaging; `installer/protected_ai_files.sha256`
  is the protected-AI manifest.
- `docs/` - the persistent record (see section 8).

## 3. Non-negotiable rules

1. **Protected AI**: never edit files listed in
   `installer/protected_ai_files.sha256`. Run
   `python scripts/check_ai_isolation.py` before every commit. This includes
   `EffectDesigner.vue`, `CollabPanel.vue`, `GenerativeFill.vue`,
   `MasteringPanel.vue`, `CoProducerPanel.vue` and the AI views/stores.
   A UI-only change there needs the owner's explicit authorization, after
   which the manifest is updated deliberately.
2. **Intro**: never change `frontend/src/components/shared/IntroSplash.vue`
   or `frontend/public/intro/*`.
3. **One engine, one project model.** Do not add a second audio engine.
4. **No LYNX runtime dependency** and no LYNX branding in the product.
5. **No fabrication**: a ledger row is only COMPLETE with evidence.
6. **Project compatibility**: schema migrations never drop unknown user data.

## 4. How to build and test

```powershell
# frontend (from frontend/)
npm test                 # Vitest, jsdom component tests included
npm run build            # vue-tsc -b && vite build  <- run this, not just vue-tsc

# backend / policy checks (from the product tree)
$py = "C:\Users\lucyn\Desktop\Cashout Studio 2.0\cashout-studio-master\backend\.venv\Scripts\python.exe"
& $py -m unittest discover -s backend\tests -v
& $py scripts\check_ai_isolation.py
& $py scripts\check_locales.py
& $py scripts\test_editions.py

# native engine (from the product tree)
cmake --build engine/build-core --target engine_tests
engine\build-core\engine_tests.exe

# VST3 build (needs external/vst3sdk, already cloned and patched)
cmake --build engine/build-vst3 --target cashout_engine
cmake --build engine/build-vst3 --target cashout_mini_test   # packaging step fails, module is built

# VST3 acceptance
& $py scripts\test_vst3_automation.py --plugin "engine\build-vst3\VST3\cashout_mini_test.vst3"
& $py scripts\test_vst3_midi.py
& $py scripts\test_vst3_automation.py --plugin "C:\Program Files\Common Files\VST3\Gatelab 2.vst3"
```

Last verified numbers: engine tests all pass; frontend 71/71 Vitest and
`vite build` exit 0; backend 17 unittest OK; editions pass; locale parity
1387 strings; AI isolation 62 protected files unchanged; Core installer
33.0 MB (41.1 MB payload) including `cashout_engine.exe`.

Toolchain: clang 23 / llvm-mingw, CMake + Ninja, Node 24, Inno Setup 6. The
Palace-Lab environment supplies them on PATH.

## 5. What has been done (verified)

The complete history is in git; the persistent record is
`docs/CASHOUT_STUDIO_2_1_COMPLETION_LEDGER.md`. Highlights of this session:

### UI redesign (all non-protected surfaces)
Design system in `frontend/src/components/shared/daw/` (`DawButton`,
`DawDialog`, `DawField`, `DawSelect`, `DawToggle`, `DawNotice`, `DawPanel`)
plus the hardware-rack theme in `frontend/src/style.css`.

| Surface | Commit |
|---|---|
| Piano Roll chrome, controls, grid, keyboard column | `074f7ab` |
| Mixer strip body, inserts, sidechain, segmented meters | `2821043` |
| Channel Rack rows, pattern bank, step-header alignment | `0170313` |
| Playlist clip chrome and context menu | `f7ccfd4` |
| Workspace shell (window strip, tools rail, revoice dialog, notices) | `87a64c8` |
| Instrument panel | `ce3f312` |
| Playlist track header | `9451608` |
| Sidebar, transport, automation editor/lane, MIDI panel, plugin rack, home, legacy header | `b79a6db`, `980bfef` |
| Project settings dialog (area 17): name, tempo, loop, master, zoom | `7e1858c` |

Design tokens: aqua `#24e1c0` / sky `#38bdf8`, near-black blue surfaces,
2 px radii, engraved labels, LED lamps, segmented meters, fader-shaped range
inputs, 13 px base type.

### VST3 hosting
- The commercial-plugin "zero parameters" problem was a **host-context bug**:
  `PluginContextFactory` had no context installed, so Cashout's own wrapper
  refused every plugin request. Installing the SDK `HostApplication` made
  commercial plugins enumerate and automate (`4fec43f`). Evidence:
  Thorus 2091 parameters, pureLimit 7, Bertom VocalCompressor 67.9% RMS
  change, Gatelab 2 11.0%, MinGW test plugin 82.4%.
- Plugin load is SEH-guarded so an MSVC plugin exception cannot kill the
  engine (`4008827`).
- Live MIDI notes, mapped CCs, pattern notes with sample offsets, sample
  accurate automation offsets, unique per-note ids, per-note expression, and
  live insert state save/restore with project persistence (`60712ac`,
  `1e79ce6`, `214e3b1`, `438c98c`, `c21e4f7`, `12cd9a4`, `affef1b`, `c1a8bf9`).
- Offline block truncation fixed: inserts used to process only 256 of a
  512-frame offline block.

### Other
- LYNX VST3 audit: LYNX hosts VST3 entirely through JUCE; no portable LYNX
  source exists (`602cfc6`, `docs/LYNX_VST3_AUDIT.md`).
- Core installer rebuilt and now ships the native engine (`3d1c94a`).
- In-app visual QA of workspace, Channel Rack and Piano Roll (`ca156b6`).
- Component test stack added (jsdom + `@vue/test-utils`), 18 component/
  schema tests.

## 6. What remains (prioritized)

1. **Out-of-process plugin isolation** - **IMPLEMENTED & VERIFIED** (`ab6d583`,
   `engine/src/vst_sandbox.cpp`, `scripts/test_vst3_sandbox.py`): `VstInsert::load`
   launches `cashout_engine.exe --vst-worker` via shared memory + Windows events.
   Crash survival (`0xc0000005` in worker -> parent survives, outputs silence,
   reloads fresh worker) and `trueBalance.vst3` load exception isolation verified.
2. **pureLimit / Thorus ignore host parameter changes** - **INVESTIGATED**: both
   receive `IParameterChanges` (`changeBlocks > 0`) and return
   `lastProcessResult == 0` (`kResultOk`) with valid `ProcessContext` tempo/timeSig.
   `pureLimit` outputs silence (`0.00000` RMS) and `Thorus` passes dry audio
   (`0.23246` RMS) untouched even on `Bypass`/`Trim` — plugin-side DSP bypass/mute
   (likely unlicensed/iLok state), not a host delivery bug.
3. **LYNX engine technology beyond FLP/VST3** - the reuse inventory
   (`docs/LYNX_SOURCE_REUSE_INVENTORY.md`) lists scheduler, built-in
   instruments/effects as "not implemented". Large, optional.
4. **End-to-end workflows A-H** from the finishing directive on a populated
   project (`verify_offline.py` 9/9 passed; browser QA on `/editor/5` verified
   Channel Rack `kick` + steps, Piano Roll, Mixer, Project Settings `128 BPM`,
   save & reload persistence with zero console errors; minor layout notes:
   Channel Rack name/delete overlap at 1174px and File menu top item clip).
5. **Clean-machine installer test**.

Blocked, needs the owner / hardware / payload:

- Physical MIDI keyboard and WASAPI input verification (needs devices).
- Producer/Complete installers (need the AI runtime payload; never install
  it on this machine).
- Protected AI/multiplayer presentation migration (needs the owner's explicit
  authorization).

## 7. Traps learned the hard way

- `vue-tsc -b` is incremental and can miss template errors. Always finish with
  `npm run build` (`vite build` catches invalid tags).
- The VST3 mini test plugin's SDK bundle-packaging step fails after linking.
  That is expected: the module at `engine/build-vst3/VST3/cashout_mini_test.vst3`
  is usable.
- VST inserts must be prepared for at least the largest mixer block. They load
  with a 4096-frame maximum on purpose.
- `IBStream::write` returns a `tresult`, not a byte count.
- A state blob is `[u32 component size][component][u32 controller size][controller]`.
- Two VST3 parameter changes at the same sample offset collapse to the last one.
- `check_ai_isolation.py` hashes the file bytes: a CRLF/LF change alone fails it.
  If a protected file must be restored, restore it and recheck.
- The dev server + backend can be run for browser QA (Vite on 5173 proxies
  `/api` to 127.0.0.1:9000); the 503s from `/api/engine/*` are expected when
  the native engine is not running.
- Do not tag 2.1.0.

## 8. Documentation map (read these before continuing)

- `docs/CASHOUT_STUDIO_2_1_COMPLETION_LEDGER.md` - the authoritative status,
  commit trail and open items.
- `docs/UI_MIGRATION_INVENTORY.md` - the 22 UI areas and their state.
- `docs/VST3_PARAMETER_AUTOMATION.md` - the whole VST3 investigation, host
  context, MIDI, expression, state, offsets.
- `docs/LYNX_VST3_AUDIT.md` and `docs/LYNX_SOURCE_REUSE_INVENTORY.md` - what
  LYNX is and what was reused.
- `docs/DAW_INTEGRATION_AUDIT.md`, `docs/DAW_ARCHITECTURE_2.md` - architecture.
- `docs/V2_1_BENCHMARKS.md`, `docs/V2_1_OFFLINE_VERIFICATION.md` - measurements.

## 9. Definition of done

Every ledger row COMPLETE with evidence, the full regression suite passing,
AI isolation passing, and the final report written. Until then, say plainly
what is open and why - never mark something complete without a passing run.
