# Cashout Studio × LYNX-SHARE: DAW Integration Audit

> **Superseded.** The architecture was corrected: LYNX is a reference only and
> Cashout's DAW does not depend on it. See `docs/DAW_ARCHITECTURE_2.md`. This
> document is kept for history, and its LYNX-bridge sections no longer
> describe the product.

Status: **phase 1 deliverable**, written from direct inspection of both trees.
Nothing in this document is copied from a README claim: each row names the
file it was observed in.

Roots verified on disk:

- Cashout Studio: `C:\Users\lucyn\Desktop\Cashout Studio 2.0\cashout-studio-master`
- LYNX-SHARE: `C:\Users\lucyn\Desktop\Cashout Studio 2.0\LYNX-SHARE-main`

Neither folder name was assumed: both were located by searching the workspace
and confirmed from their build files (`frontend/package.json`,
`CMakeLists.txt`).

---

## 1. Cashout Studio's existing architecture

| Layer | Technology | Entry points |
|---|---|---|
| Desktop shell | Python + pywebview (WebView2), loopback uvicorn | `backend/run_desktop.py` |
| Backend | FastAPI, SQLite, per-profile data | `backend/app/main.py`, `backend/app/db.py` |
| Frontend | Vue 3 + TypeScript + Pinia + Tailwind 4, Vite 8 | `frontend/src/main.ts`, `frontend/src/App.vue` |
| Native audio engine | C++17, WASAPI, JSON-lines over TCP | `engine/src/main.cpp`, `engine/src/device.cpp` |
| VST3 host | C++17 out-of-process editor/processor | `host/main.cpp` |
| Installer | Inno Setup | `installer/cashout-studio.iss` |

Two audio paths coexist deliberately:

- **Native engine** (`cashout_engine.exe`): a real-time WASAPI render thread,
  MMCSS "Pro Audio" priority, 128 stereo tracks, 8192 clips, 8 insert slots per
  track plus master, lock-free command ring (`engine/src/mixer.h:36-38`,
  `engine/src/device.cpp:352-436`).
- **Web Audio engine** (`frontend/src/audio/`): the timeline, channel rack,
  metronome and export all schedule in the browser (`timelineEngine.ts`,
  `channelRack.ts`, `mixerEngine.ts`).

The backend owns the engine process and speaks newline-delimited JSON to it
(`backend/app/native_engine.py`); the UI reaches the same engine through
`/api/engine/*` (`backend/app/api/routes_engine.py`).

Project storage is an opaque JSON document per project (`projects.data_json`,
`backend/app/db.py:64-72`) plus a track library in SQLite. The shape of that
JSON is owned by the frontend (`frontend/src/audio/timelineTypes.ts`:
`TimelineProject`, `TimelineLane`, `Clip`, `ChannelRack`, `RackChannel`,
`RackNote`), which is why versioned migrations are cheap to add.

## 2. LYNX-SHARE's DAW architecture

LYNX is a C++20 DAW whose core is deliberately JUCE-free and whose app is
JUCE 8.

| Layer | Technology | Entry points |
|---|---|---|
| Core model + DSP | C++20 static library `lynx_core` | `src/core/Song.h`, `src/core/Scheduler.h`, `src/core/RackRenderer.h` |
| Low-level project reader | C++20 | `src/flp/Flp.cpp` |
| App / device / plugin host | JUCE 8 (AGPL) | `src/engine/AudioEngine.cpp`, `src/engine/PluginHost.cpp` |
| UI | JUCE | `src/ui/`, `src/Main.cpp` |
| Relay server | Python | `server/app/lynx_relay.py` |

`lynx_core` links no JUCE target: its include directories are only `src` and
`third_party/sse2neon` (`CMakeLists.txt:372`). It contains:

- `Song` model at 960 PPQ: channels, patterns, notes, clips, mixer, automation,
  arrangements, clip grid (`src/core/Song.h:29-3533`).
- Sample-accurate `Scheduler` with a fixed-capacity event buffer, no
  allocation on the audio thread (`src/core/Scheduler.h:1-4`, `93-114`).
- `RackRenderer`: chunked rendering, mixer layers, PDC, automation, worker
  pool (`src/core/RackRenderer.h:654-1154`).
- All built-in instruments and effects (`src/core/Instruments.cpp`,
  `src/core/Effects.cpp` and the per-engine files).
- Every project importer/exporter: `.flp`, `.als`, `.dawproject`, `.flm`,
  `.band`, `.blx`, tracker modules (`CMakeLists.txt:70-372`).

The app adds the audio device, plugin hosting, native project file and UI on
top (`docs/ARCHITECTURE.md`, `src/engine/PluginHost.h`).

## 3. Existing Cashash-specific DAW functionality (works, to preserve)

- Native WASAPI output, shared/exclusive, buffer and latency control
  (`engine/src/device.cpp`).
- 128-track mixer with inserts, constant-power pan, smoothed gain, capture
  ring, meters (`engine/src/mixer.cpp:195-314`).
- Mastering chain with reference matching and loudness measurement
  (`engine/src/mastering.cpp`).
- Live VST3 inserts when built with the SDK (`engine/src/vst_insert.cpp`).
- Timeline editing: clips, trimming, splitting, snapping, undo/redo
  (`frontend/src/stores/editor.ts`, `TimelineClip.vue`).
- Channel rack with step sequencer and sample pitching (`channelRack.ts`).
- Piano roll (notes, resize, velocity, snap) (`PianoRoll.vue`).
- Host-authoritative multiplayer over WebSocket with token-scoped guest
  access (`backend/app/collab.py`, `frontend/src/stores/collab.ts`).
- Project library, profiles, autosave guard, bilingual UI.

## 4. Existing LYNX DAW functionality (reusable)

Channel Rack, multi-pattern editing, Piano Roll with scale/chord tools and
`.mid` import/export, Playlist with audio/pattern/automation clips, 500-insert
mixer with sends and sidechain, VST3/CLAP hosting with sandboxing, FL/Ableton
project interchange, PDC, freeze, render-ahead, and a very large automated
test suite (`docs/STATUS.md:15-110`, `docs/ROADMAP.md`).

## 5. Reusable components

| LYNX component | Evidence | Decision |
|---|---|---|
| `lynx_core` (Song, Scheduler, RackRenderer, instruments, effects) | builds as `liblynx_core.a` with this machine's clang 23 / llvm-mingw | **Reuse**, behind an adapter |
| `.flp` / `.als` / `.dawproject` importers | `FlpImport.h:80`, `AlsImport.h:54` | **Reuse** through a converter |
| `Song` model + PPQ | `Song.h:29-51` | **Reuse** as the import-side model |
| MIDI helpers | `MidiImport.h`, `NoteTools.cpp` | Reuse where the frontend file does not already cover it |
| Built-in instruments/effects | `Instruments.h:546`, `Effects.h:264-267` | Reuse inside the core; not yet exposed by Cashout |
| LYNX UI | `src/ui/` (JUCE) | **Do not integrate** |
| LYNX app shell / device layer | `src/engine/AudioEngine.cpp` (JUCE) | **Do not integrate** |

The decisive experiment: `cmake -DLYNX_BUILD_APP=OFF` configures cleanly and
`lynx_core` compiles to `liblynx_core.a` with clang 23/llvm-mingw. Only two
missing transitive includes had to be supplied as compiler flags
(`<cmath>`, `<cstdlib>`); no LYNX source was edited.

## 6. Components that must remain Cashout-specific

- The application shell: pywebview + FastAPI + Vue.
- The native WASAPI device/transport (`engine/src/device.cpp`) and its TCP
  protocol.
- VST3 hosting through `host/` (`host/main.cpp`), which is already a
  crash-isolated process.
- The project library, profiles, SQLite schema.
- The multiplayer session layer in `backend/app/collab.py`.
- The **entire visual identity and the intro video sequence**
  (`IntroSplash.vue` + `public/intro/cashout-intro.mp4`).
- All AI systems (section 18).

## 7. Components that need adapters or bridges

1. **LYNX import → Cashout project.** LYNX produces a `Song`; Cashout stores a
   `TimelineProject` JSON. A C++ bridge links `lynx_core`, imports the file and
   emits a neutral song JSON; a Python converter maps it into Cashout's model
   and writes the import report.
2. **Edition selection.** A packaging concern shared by installer, backend and
   frontend: `edition.json` → `/api/edition` → UI availability.
3. **Note model.** LYNX `Note` is tick-based at 960 PPQ; Cashout `RackNote` is
   step-based. 240 ticks = 1 step at 4 steps per beat.

## 8. Components that should not be integrated

- LYNX's JUCE UI and window system (would replace Cashout's identity and
  require MSVC + JUCE).
- LYNX's `AudioEngine` device stack (duplicate of Cashout's WASAPI engine and
  a second authoritative engine - explicitly forbidden by the spec).
- LYNX's `.lynx` project format as Cashout's storage (Cashout already has a
  project model; a second disconnected one is forbidden).
- LYNX's relay server as Cashout's multiplayer (Cashout's is host-authoritative
  and already integrated).

## 9. Audio engine compatibility

| Aspect | Cashout native engine | LYNX core | Compatibility |
|---|---|---|---|
| Language | C++17 | C++20 | Build the bridge as C++20; the engine can stay C++17 |
| Device I/O | WASAPI, own render thread | JUCE in `src/engine` | Only Cashout's is used |
| Real-time model | lock-free command ring + atomics | immutable snapshots + atomics | Same philosophy; adapters can be lock-free |
| Sample formats | planar float buffers | float buffers | Compatible |
| Tempo/PPQ | tempo stored, no scheduling | 960 PPQ scheduler | LYNX brings what Cashout lacks |
| Instruments | sample playback only | full instrument set | LYNX core adds them, but exposing them needs a new engine command surface |

Conclusion: the two engines cannot both own the device. Cashout's WASAPI
engine stays authoritative for output; `lynx_core` is used as a library for
model, conversion and (later) sequencing, never as a second device owner.

## 10. Project format compatibility

| Format | Cashout today | LYNX | Plan |
|---|---|---|---|
| Cashout project JSON (`version: 1`) | read/write | - | Keep authoritative; add versioned migration for new optional fields |
| `.flp` | none | full import, export | Import through the bridge; never overwrite the source |
| `.als` | none | import + export | Import through the bridge |
| `.dawproject` | none | import/export | Later, same adapter |
| `.flm`, `.band`, `.blx`, tracker modules | none | import | Later |
| `.mid` | library files (AI transcription) | import/export | Piano roll now imports/exports `.mid` directly |
| `.lynx` | none | native JSON | Read-only reference, not adopted |

All new Cashout fields (`Clip.gain/muted/fadeIn/fadeOut`, `TimelineLane.color/
liveInserts`, `RackChannel.color/scale/stepVelocity/enabled`, `ChannelRack.swing`)
are optional, so old projects load unchanged. No migration is required for
reading; saving adds the fields.

## 11. Plugin hosting compatibility

- Cashout: VST3 only, out-of-process host (`host/main.cpp`), print-to-track
  workflow because the timeline runs in the browser; live inserts only in the
  native engine (`engine/src/vst_insert.cpp`).
- LYNX: VST3 + CLAP (+ VST2/LV2/AU), background scanning in child processes,
  crash guard, optional sandbox (`docs/STATUS.md:872-889`).

Plan: keep Cashout's VST3 host as the plugin authority. LYNX's hosting is
JUCE-based and would drag in a second plugin stack; only its *design*
(out-of-process scanning, crash isolation) is adopted as guidance. Cashout
already scans/hosts out of process. No plugin format was removed.

## 12. UI integration strategy

- Cashout's design language is the hardware-rack one in `style.css`: near-black
  blue surfaces, aqua `#24e1c0` / sky `#38bdf8`, 2 px radii, engraved labels,
  LED indicators, segmented meters, fader-shaped range inputs, dense 13 px
  type. It is preserved and extended, never replaced.
- The **intro sequence is untouched**: `IntroSplash.vue` still plays
  `/intro/cashout-intro.mp4`, with its boot readout, watchdog, skip and
  "don't show again" behaviour.
- LYNX's UI is not used at all.
- DAW improvements are made in Cashout's own components (Piano Roll, Channel
  Rack, Mixer, Playlist), in the same visual language.

## 13. Multiplayer integration findings

Cashout already has a working host-authoritative session: token, per-lane
document, WebSocket patch/cursor/transport/chat, guest HTTP confinement
(`collab.py:53-357`). LYNX has a much more advanced entity-replication design
with encrypted invites, proposals/commits, replay and permissions
(`docs/design/ONLINE_SESSIONS.md`, `src/core/LiveSession.h`).

Decision: keep Cashout's implementation as the integrated one (it is already
inside the product and fits its document model). Adopt from LYNX's design, as
increments: bounded replay/reconnect and per-peer permissions are the two
highest-value gaps. Not a CRDT: LYNX's own design is host-ordered, which
matches Cashout's.

## 14. Licensing and third-party findings

- Cashout was MIT (`LICENSE`, copyright Alexander Diienno / Cashout Pt.5).
- LYNX is AGPL-3.0 (`LYNX-SHARE-main/LICENSE`).
- The project owner directed the move to AGPL-3.0; `LICENSE` now carries the
  AGPL-3.0 text, `NOTICE` records both copyrights and the LYNX attribution, and
  `LICENSE.ru.md` points at the authoritative English text.
- LYNX's own dependencies have separate licenses (JUCE AGPL, VST3 SDK GPLv3
  option, ASIO GPLv3 option, LAME LGPL, WavPack BSD, Vorbis BSD, Monocypher
  BSD/CC0, …) - see `LYNX-SHARE-main/THIRD_PARTY.md`. Any component actually
  redistributed must ship its notice. The Core edition redistributes none of
  LYNX's third-party binaries.
- Cashout's existing MIT-era notices are preserved in `NOTICE` and in the git
  history of this tree.

## 15. Proposed final architecture

```
┌──────────────────────────── Cashout Studio (product) ────────────────────────────┐
│ Vue 3 UI (identity + intro preserved, DAW editors upgraded, edition-aware)        │
│        │  /api/*                                                                  │
│ FastAPI backend ── SQLite project library ── edition.json → /api/edition          │
│        │                                                                          │
│        ├── cashout_engine.exe (authoritative WASAPI output, mixer, VST3 inserts)   │
│        └── lynx_bridge.exe (new, links lynx_core)                                  │
│                 ├─ reads .flp/.als/... into LYNX Song                             │
│                 └─ emits neutral song JSON + import report                        │
└───────────────────────────────────────────────────────────────────────────────────┘
```

Rules:

1. One device owner: Cashout's engine.
2. One project authority: Cashout's `TimelineProject` JSON.
3. `lynx_core` is a library behind the bridge, never a second app.
4. The AI stack is outside this picture and unchanged.

## 16. Known risks and testing requirements

| Risk | Why | Mitigation |
|---|---|---|
| Two engines competing | Cashout native + LYNX renderer | LYNX core used for import/conversion only; no device opened |
| Toolchain mismatch | LYNX targets MSVC, this machine has clang | Verified: `lynx_core` builds; bridge pinned to C++20 and the same flags |
| Missing transitive includes | LYNX relies on MSVC's headers | Supply flags, never edit LYNX sources |
| AGPL obligations | LYNX is copyleft | Corresponding source + notices; no removal of attribution |
| Project data loss | New optional fields, migrations | Optional fields only; backups; never overwrite imported source |
| AI regression | Edition gating touches routing | Edition gating only in `main.py`; AI files hashed and verified unchanged |
| Installer size | Frozen app is large | Separate payload per edition; measured, not estimated |
| Long-file performance | Piano Roll / Playlist | Snapping, no per-frame graph rebuild, offline render for bounce |

Tests required (and what was implemented):

1. Engine sequencing and mixer - LYNX core's own test suite remains available;
   Cashout's engine has no test suite in-tree (documented gap).
2. Piano roll editing - automated MIDI round-trip tests + `vue-tsc`.
3. Edition packaging - `scripts/test_editions.py`.
4. AI isolation - `scripts/check_ai_isolation.py` (66 files hashed).
5. Frontend build - `npm run build` (Vite + vue-tsc).
6. Installer verification - inspect the built installer's file list per
   edition (`build/installer/edition_sizes.json`).

## 17. Protected AI boundary

Every one of these is unchanged and verified by hash
(`installer/protected_ai_files.sha256`):

- Backend: `config.py`, `audiocpp.py`, `audio_buffers.py`, `stems.py`,
  `midi.py`, `voices.py`, `separation.py`, `spotify.py`, `init_progress.py`,
  `orchestrator/*`, and the AI route modules (`routes_orchestrator.py`,
  `routes_proxy.py`, `routes_yue2_upload.py`, `routes_voices.py`,
  `routes_midi.py`, `routes_stems.py`, `routes_separation.py`,
  `routes_treblo.py`, `routes_spotify.py`, `routes_lora_dataset.py`,
  `routes_coproducer.py`).
- Frontend: the AI stores, API clients, views (`ace-step`, `stable-audio`,
  `voices`, `separation`, `treblo`, `yue2`, `lora`), and the AI panels of the
  editor.
- External patches and `setup_models.*`.

The only AI-adjacent change is in `backend/app/main.py`, which now mounts
those routers conditionally by edition. No AI module was edited, and no model
was downloaded or run.

## 18. Verified integration results

Recorded from actual runs on 2026-12-08/09, not from expectations:

| Check | Result |
|---|---|
| `lynx_core` builds with clang 23 / llvm-mingw | `liblynx_core.a` linked (only two missing transitive includes supplied as flags) |
| LYNX offline renderer builds | `renderwav.exe` (23 MB) |
| FLP fixture written by LYNX's own writer | `test.flp` accepted by the importer |
| Render of the fixture | 5.0 s WAV, 4 notes, 1 sampler channel, peak 0.2317 |
| Cashout import endpoint `POST /api/import/lynx` | HTTP 200, track created, WAV served back (882 044 bytes) |
| Core installer | `CashoutStudio-0.1.0-core.exe`, **40.2 MB** (payload 63.3 MB) |
| Producer / Complete installers | **Not built**: the existing AI runtime binaries are absent from this machine and installing them is prohibited. The build script refuses rather than mislabel an installer. |
| Protected AI files | 66 files hashed, unchanged |
| Frontend | `vue-tsc` clean, Vite build succeeds, 10 unit tests pass |

The renderer's own report for the fixture:

```
120.0 BPM, 1 channels, pattern "Test Pattern" (4 notes), 2 loops, 5.0 s
   0 Test Kick                    -> sampler
mixer: 125 edges (0 with PDC delay), 0 tracks with effects
peak before normalizing: 0.2317
```

