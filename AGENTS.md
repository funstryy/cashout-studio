# AGENTS.md - Cashout Studio 2.1 continuation

Read this first, then `docs/CASHOUT_STUDIO_2_1_COMPLETION_LEDGER.md` and
`docs/UI_MIGRATION_INVENTORY.md`. They are the persistent record.

## The goal

> Complete the entire Cashout Studio project according to the root AGENTS.md,
> all existing specifications, and the remaining-work inventory. Inspect the
> actual repository state first. Implement every remaining actionable
> requirement, run the appropriate tests, fix failures, verify the changes,
> commit completed milestones, and maintain a persistent completion ledger. Do
> not stop because the conversation is long, a task is difficult, or an
> unrelated task is blocked. Only declare completion when every acceptance
> criterion has evidence of passing verification. Preserve all protected AI
> implementations and functionality. Do not fabricate tests, results, or
> completed work.

The owner also wants: a professional desktop DAW, Cashout's own identity
(hardware-rack design, aqua/sky palette, 2px radii, engraved labels, LED
meters, dense typography), the original intro untouched, and reuse of LYNX-SHARE
technology where it genuinely helps - never as a runtime dependency.

## Where you are

- Product tree: `C:\Users\lucyn\Desktop\Cashout Studio 2.0\Cashout Studio V2.0.0`
- LYNX reference (read-only): `C:\Users\lucyn\Desktop\Cashout Studio 2.0\LYNX-SHARE-main`
- Branch: `feature/cashout-studio-2.1`
- Last verified HEAD when this file was written: `d886ea9`
- Working tree: clean. Keep it clean; do not reset or discard history.

## Ground rules (non-negotiable)

1. **Protected AI**: never modify the files listed in
   `installer/protected_ai_files.sha256`. Check with
   `scripts/check_ai_isolation.py` before every commit. UI-only changes to AI
   presentation require the owner's explicit authorization, and then the
   manifest is updated deliberately.
2. **Intro**: never change `frontend/src/components/shared/IntroSplash.vue`
   or `frontend/public/intro/*`.
3. **No LYNX runtime dependency**: LYNX is a reference and a source donor.
   Reused source must be compiled into Cashout (see
   `engine/third_party/lynx_flp`), never launched as another app.
4. **No fabrication**: do not claim a test passed unless you ran it. Do not
   mark a ledger item complete without evidence.
5. **Project compatibility**: schema v2 with migrations that preserve unknown
   keys (`frontend/src/audio/projectSchema.ts`). Never silently drop user data.
6. One coherent engine and project model. Do not add a second audio engine.
7. Commit each verified milestone with a descriptive message. Do not tag 2.1.0.

## Environment

Toolchain (this machine):

- clang / clang++ 23 at `C:\Users\lucyn\Desktop\PalaceLab\Tools\llvm-mingw\bin`
- CMake and Ninja from PalaceLab `Tools\`; Node 24 and npm from `Tools\node`
- Inno Setup at `%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe`
- A lightweight backend venv already exists at
  `...\cashout-studio-master\backend\.venv` (FastAPI, uvicorn, numpy, psutil,
  PyInstaller). Reuse it, or create one with
  `python -m venv .venv; .venv\Scripts\pip install -r backend\requirements.txt`.

Commands (run from the product tree):

```powershell
# frontend
cd frontend; npm test; npx vue-tsc -b; npm run build

# backend tests and policy checks
$py = "C:\Users\lucyn\Desktop\Cashout Studio 2.0\cashout-studio-master\backend\.venv\Scripts\python.exe"
& $py -m unittest discover -s backend\tests -v
& $py scripts\check_ai_isolation.py
& $py scripts\check_locales.py
& $py scripts\test_editions.py

# native engine (no VST3)
cmake -S engine -B engine/build-core -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCASHOUT_ENGINE_VST3=OFF -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build engine/build-core --target engine_tests engine_bench
engine\build-core\engine_tests.exe    # 71/71 assertions at last run
engine\build-core\engine_bench.exe

# VST3 build (optional; needs the SDK)
git clone --depth 1 --recurse-submodules --shallow-submodules `
  https://github.com/steinbergmedia/vst3sdk.git external\vst3sdk
powershell -File scripts\patch_vst3sdk.ps1
cmake -S engine -B engine/build-vst3 -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCASHOUT_ENGINE_VST3=ON -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build engine/build-vst3 --target cashout_engine
# the same-toolchain VST3 test plugin (opt-in):
cmake -S engine -B engine/build-vst3 -DCASHOUT_BUILD_VST3_TEST_PLUGIN=ON
cmake --build engine/build-vst3 --target cashout_mini_test
# then: python scripts\test_vst3_automation.py --plugin <module path>
```

Environment caveats learned the hard way:

- The VST3 SDK is a dependency, gitignored. After any re-clone, apply
  `scripts/patch_vst3sdk.ps1` (MinGW has no `std::aligned_alloc`).
- The SDK's bundle-packaging step fails after linking the test plugin; the
  module itself is produced at `build-vst3/VST3/<name>.vst3` and is usable.
- If npm reports `ENOSPC`, clear regenerable caches (`npm cache clean` or
  delete `%LOCALAPPDATA%\npm-cache`), never source or user data.
- If `vue-tsc` reports a JavaScript heap OOM, the machine is out of memory -
  usually a browser holding tens of GB. Do not kill the owner's apps; ask
  them to free memory, or work on the native engine meanwhile.

## Verified state (last reports)

- Native engine: 71 assertions pass (sequencer, instruments, effects,
  automation, MIDI, routing/sends, sidechain, input monitoring/recording).
- Frontend: 53 tests pass; `vue-tsc` clean.
- Backend: unittest suite passes (FLP mapping, rack render, presets, ...).
- AI isolation: 62 protected source files unchanged.
- Editions: Core payload builds (`CashoutStudio-2.0.0-core.exe`, 32.8 MB at V2.0.0).
- VST3: SDK integrated; Cashout's own test plugin enumerates Gain and
  automates (RMS 0.165 -> 0.216). Commercial controllers report 0 parameters.

## What is done (do not redo)

- Native sequencer, sampler, polyphonic synth, nine native effects, mixer
  inserts/parameters/bypass, automation engine + editor, native WinMM MIDI
  (replacing Web MIDI), routing/sends, sidechain, instrument presets, input
  capture pipeline, FLP import through the native engine, project schema v2 +
  migrations + autosave/recovery, benchmarks, offline checks.
- The design system (`frontend/src/components/shared/daw/`) and migration of
  every non-protected surface with generic controls (see the UI inventory).

## Remaining work, in priority order

### 1. UI redesign completion (actionable now)

Remaining: the main shell composition, the piano-roll grid chrome, the mixer
strip body layout, and the piano keyboard column. Work surface by surface:
read the file, migrate to the shared primitives/tokens, then run
`npx vue-tsc -b`, `npm test`, `scripts\check_locales.py`,
`scripts\check_ai_isolation.py`, and commit.

Acceptance: no local one-off button/select/toggle markup remains in
non-protected components; all checks above pass for each commit.

### 2. VST3 commercial-controller parameters (investigation)

Current evidence (`docs/VST3_PARAMETER_AUTOMATION.md`): commercial controllers
have a plugin-owned vtable, correct slot 8, a successful component-state
handshake, one unit, and exactly one refused host request
(`hostRequests: 1, hostCreated: -1` = IMessage with a foreign class id).
Supplying a correctly reference-counted `HostMessage` crashes the plugin, so
it expects an object of its own class.

Next experiments: log the requested cid as well as iid; test the plugin's
message id expectations against `IMessage` helpers; consider hosting the
plugin through its editor process; or accept the boundary as documented.

Acceptance: either the acceptance test passes on a commercial plugin, or the
investigation ends with a precise, evidence-backed conclusion in the doc.

### 3. Hardware verification (blocked on the owner)

- MIDI keyboard: run `midiOpen`, play, record, verify a take.
- Audio input: open the capture device, monitor, record, save, place on the
  Playlist.
The software paths are implemented and deterministically tested; physical
verification needs devices.

### 4. Producer/Complete installers (blocked on the payload)

The AI runtime payload is not on this machine and must not be installed here.
`build_installer.py --edition producer|complete` will produce them on a machine
that has `external/audio.cpp` built. Core builds today.

### 5. Protected AI/multiplayer view migration (blocked on a decision)

Needs the owner's explicit "authorize UI-only edits" before touching files in
the protected manifest. If declined, close the item as not authorized.

## Definition of done

Every row of the ledger is COMPLETE with evidence, the full regression suite
passes, AI isolation passes, and the final report is written. Until then, say
plainly what is open and why.
