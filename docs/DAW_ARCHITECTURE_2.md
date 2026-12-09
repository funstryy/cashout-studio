# Cashout Studio 2.0 - Independent DAW Architecture & LYNX Parity Study

Status: Phase 0 deliverable.
Author: development session of 2026-12-09.
Supersedes: `docs/DAW_INTEGRATION_AUDIT.md` (kept for history).

This document is the architectural correction requested after the
LYNX-bridge direction. It states what Cashout is now, what LYNX does as a
reference, the gap between them, and how each gap is closed inside Cashout.

---

## 0. Decision

**LYNX is a reference, not a dependency.** Cashout's DAW is built by Cashout,
for Cashout, on Cashout's own project model and audio path.

Consequences, applied in this session:

- Removed from the product: `backend/app/lynx_bridge.py`,
  `backend/app/api/routes_import.py`, `scripts/build_lynx_bridge.ps1`,
  `scripts/test_lynx_bridge.py`, `engine/lynx/`, `lynx_render.exe` from the app
  payload, and the `collect_lynx_renderer()` build step.
- No Cashout build target links `lynx_core`, and no runtime path executes
  `lynx_render.exe`.
- LYNX's source tree is read only. No LYNX code is compiled into or shipped
  with Cashout.
- The FL Studio import feature that the bridge provided is **not** retained in
  that form. FLP compatibility is now a Cashout-owned feature to implement
  (section 13); until it exists, the DAW does not claim it.

---

## 1. What exists in Cashout today (observed)

| Layer | Implementation | Location |
|---|---|---|
| Desktop shell | pywebview + uvicorn | `backend/run_desktop.py` |
| Backend | FastAPI, SQLite, profiles | `backend/app/main.py`, `backend/app/db.py` |
| Native engine | C++17, WASAPI, TCP JSON-lines | `engine/src/main.cpp`, `engine/src/device.cpp`, `engine/src/mixer.cpp` |
| VST3 host | C++17, separate process | `host/main.cpp` |
| Frontend DAW | Vue 3 + Web Audio | `frontend/src/views/editor/EditorPage.vue`, `frontend/src/audio/` |
| Project model | Versioned JSON in SQLite | `frontend/src/audio/timelineTypes.ts`, `backend/app/api/routes_projects.py` |
| Multiplayer | Host-authoritative WS | `backend/app/collab.py`, `frontend/src/stores/collab.ts` |
| Editions | Inno Setup components + `edition.json` | `installer/cashout-studio.iss`, `backend/app/edition.py` |

Two audio paths exist today:

1. **Web Audio** in the frontend (timeline clips, rack, mixer inserts,
   metronome, export).
2. **Native WASAPI engine** (`cashout_engine.exe`): 128 tracks, clips,
   per-track inserts, master chain, mastering, analysis, capture.

They are not interchangeable yet: the frontend works without the native
engine, and the native engine has no sequencer. This is the central
architectural debt the reconstruction has to pay off - not by adding a third
engine, but by moving sequencing and instruments into the native one and
letting the Web path remain a fallback.

---

## 2. LYNX as reference: how each system works

Each entry answers: what it does / data / interaction / communication /
audio-or-MIDI flow / Cashout today / Cashout gap / planned Cashout design.

### 2.1 Song and project representation

1. **What**: the whole document - channels, patterns, notes, clips, mixer,
   automation, arrangements, clip grid.
2. **Data**: `Song` in `src/core/Song.h:3077-3533`, composed of `Pattern`
   (`2055`), `Note` (`1877`), `Clip` (`2387`), `PlaylistTrack` (`2644`),
   `MixerTrack` (`1698`), `Arrangement` (`2786`). 960 PPQ, tick-based.
3. **Interaction**: every editor edits the same `Song`; ids (`uid`) keep
   entities stable across sessions.
4. **Communication**: UI edits a copy, publishes an immutable snapshot to the
   audio thread (`SnapshotExchange.h`).
5. **Flow**: tick events -> scheduler -> instruments -> mixer.
6. **Cashout today**: `TimelineProject` JSON (lanes, clips, master, rack, bpm,
   loop) in `timelineTypes.ts`, saved by the projects API.
7. **Gap**: no patterns as first-class song objects, no mixer routing model,
   no automation model, no markers, no versioned migrations.
8. **Planned**: extend `TimelineProject` with versioned schema, patterns,
   automation, markers and mixer graph; migrate on load (section 12).

### 2.2 Track and channel representation

1. **What**: three distinct things - playlist track (arrangement row), mixer
   insert (signal path), channel (generator/instrument).
2. **Data**: `PlaylistTrack` (`2644`), `MixerTrack` (`1698`),
   `ChannelDef` (`1049`).
3. **Interaction**: channel settings, mixer strip, playlist row each edit
   their object.
4. **Communication**: channel -> mixer assignment; playlist track -> mixer.
5. **Flow**: channel renders into its mixer insert; the playlist places clips.
6. **Cashout today**: `TimelineLane` merges "track" and "mixer channel"
   (`timelineTypes.ts:35-42`); the rack has separate `RackChannel`.
7. **Gap**: no separation of arrangement tracks from mixer channels, no
   routing between them.
8. **Planned**: keep the merged lane as the arrangement+mixer unit for now,
   add `mixer` fields (sends, output) and a rack-channel-to-lane mapping.

### 2.3 Channel Rack

1. **What**: pattern-based step sequencing and note editing per channel.
2. **Data**: channels with step data or notes; patterns own the note data
   (`Pattern`), the channel owns the sound.
3. **Interaction**: paint steps, open piano roll, mute/solo, per-channel
   controls, pattern switching.
4. **Communication**: rack edits mutate the published song snapshot.
5. **Flow**: steps/notes -> scheduler -> instrument voices.
6. **Cashout today**: one channel set, one implicit pattern, boolean steps,
   notes, pitch, volume/pan/mute/solo, swing, per-step velocity, channel
   enable/order/colour (`ChannelRack.vue`, `channelRack.ts`).
7. **Gap**: multiple named patterns, pattern colour/duplication, per-step
   probability, channel grouping, instrument assignment (channels are samples).
8. **Planned**: `RackPattern[]` snapshots per channel with an active pattern;
   pattern CRUD in the rack header; persisted in the project.

### 2.4 Piano Roll

1. **What**: MIDI note editing for a channel.
2. **Data**: `Note` (position, length, key, velocity, pan, fine pitch, mute,
   slide/porta).
3. **Interaction**: draw/move/resize/delete, multi-select, tools, scale,
   chords, velocity lane, ghosts.
4. **Communication**: edits the pattern's note list.
5. **Flow**: notes -> scheduler at exact samples.
6. **Cashout today**: multi-select/marquee, group move/resize, clipboard,
   quantize, scale highlight/snap, chord stamp, strum, arp, ghosts,
   velocity/pan/fine-pitch lanes, mute, PC keyboard, `.mid` import/export
   (`PianoRoll.vue`, `midiFile.ts`).
7. **Gap**: slide/portamento, note groups, per-note colour, MIDI device input,
   note preview through the native engine, loop region inside the roll.
8. **Planned**: slide/porta flags in `RackNote` consumed by the sampler;
   MIDI input via Web MIDI into the roll; native preview.

### 2.5 Playlist / arrangement

1. **What**: arrangement of pattern, audio and automation clips on tracks.
2. **Data**: `Clip` (kind, position, length, track, pattern/channel ref,
   trim, fades, gain, mute), multiple `Arrangement`s.
3. **Interaction**: move/trim/split/duplicate, multi-select, markers, loop,
   zoom, track menus.
4. **Communication**: clips reference patterns/channels; editing updates song.
5. **Flow**: arrangement -> scheduler -> channels.
6. **Cashout today**: audio clips only, with move/trim/split/snap/gain/mute/
   fades/context menu, track colours and reorder, ruler, loop, peer cursors
   (`TimelineLane.vue`, `TimelineClip.vue`, `EditorPage.vue`).
7. **Gap**: pattern clips, automation clips, multi-clip selection/marquee,
   markers, tempo/time-signature changes, track grouping/heights, multiple
   arrangements.
8. **Planned**: add clip kinds (`audio | pattern | automation`) to `Clip`;
   pattern clips resolve to the active rack pattern; automation clips bind to
   a parameter target.

### 2.6 Mixer

1. **What**: console summing, inserts, sends, routing, master.
2. **Data**: `MixerTrack` (volume, pan, routes, sends, 10 slots, PDC).
3. **Interaction**: faders, pans, mute/solo, slot drag, routing menu.
4. **Communication**: channels feed inserts; inserts route to master/sends.
5. **Flow**: track buffers -> insert chain -> sum -> master.
6. **Cashout today**: native engine mixer with 8 inserts/track and master
   (`engine/src/mixer.cpp`); Web mixer strips with live insert chains
   (`MixerPanel.vue`, `customEffects.ts`).
7. **Gap**: one authoritative mixer; sends/buses/sidechain; plugin parameter
   control from the native side; consistent state between native and Web.
8. **Planned**: the native mixer is authoritative when the engine is open;
   the Web mixer is the fallback. Both read the same project settings. Do not
   add a third graph.

### 2.7 Instruments

1. **What**: sound generators driven by MIDI notes.
2. **Data**: `InstrumentKind` + settings in `ChannelDef`; `Instrument`
   interface (`Instruments.h:47`).
3. **Interaction**: choose instrument, edit parameters/presets.
4. **Communication**: instruments own voices; the rack owns instruments.
5. **Flow**: note on/off -> voices -> channel buffer.
6. **Cashout today**: sampler only - a buffer with playback rate from key
   (`channelRack.ts`), no synth engine, no instrument registry.
7. **Gap**: instrument abstraction, synth, drums, presets, VST3 instruments.
8. **Planned**: `Instrument` interface in the engine with a sampler first,
   then a subtractive synth; the rack channel references an instrument id.

### 2.8 Effects

1. **What**: per-channel and per-insert processors.
2. **Data**: `EffectSlot` (`Song.h:1384`), `EffectKind` (`1191`).
3. **Interaction**: add/move/bypass/remove/preset, parameter editor.
4. **Communication**: slot chain inside the mixer track.
5. **Flow**: buffer -> effect -> next.
6. **Cashout today**: native mastering chain and VST3 inserts; Web Audio
   primitives in `customEffects.ts` (gain, filter, drive, bitcrush, delay,
   reverb, compressor, chorus, tremolo, pan).
7. **Gap**: the same effect set available in both paths; native built-in
   effects beyond mastering; parameter automation/persistence per slot.
8. **Planned**: native effect registry mirroring the Web primitives (original
   DSP), each with parameters; presets stored in the project.

### 2.9 Audio scheduling

1. **What**: turning ticks into sample-accurate note events.
2. **Data**: `EventBuffer` (fixed capacity), `ScheduledNotes`, `ScheduleIndex`.
3. **Interaction**: none directly - transport drives it.
4. **Communication**: reads the published snapshot only.
5. **Flow**: `[startTick, startTick + block)` -> events with sample offsets.
6. **Cashout today**: Web Audio look-ahead scheduling every 25 ms in
   `channelRack.ts`; native engine advances position by rendered frames
   (`mixer.cpp:302-313`); no native note scheduler.
7. **Gap**: native sequencer, sample-accurate MIDI events.
8. **Planned**: a native `Scheduler` over a lock-free project snapshot, with
   event buffers of fixed capacity and no allocation in the callback.

### 2.10 MIDI

1. **What**: file import/export, device input, recording, CC.
2. **Data**: `RawEvent`/`ParsedMidi`, note events.
3. **Interaction**: keyboard/MIDI input, record, import/export.
4. **Communication**: MIDI thread -> command queue -> audio.
5. **Flow**: device -> queue -> recording buffer / live voices.
6. **Cashout today**: `.mid` import/export in the Piano Roll
   (`midiFile.ts`); no MIDI device input; mic recording only.
7. **Gap**: device input/output, CC, clock, MIDI recording.
8. **Planned**: Web MIDI input into the roll; native MIDI in through the
   engine's command ring; `.mid` remains the interchange format.

### 2.11 Automation

1. **What**: time-varying parameters.
2. **Data**: `Automation`, `AutomationPoint`, `AutomationLfo`,
   `AutomationTarget`.
3. **Interaction**: right-click a control -> automation clip -> point editor.
4. **Communication**: targets resolved to channel/mixer/plugin parameters.
5. **Flow**: automation values applied per block before DSP.
6. **Cashout today**: none (settings are static).
7. **Gap**: the whole system.
8. **Planned**: `AutomationLane` in the project, targeting a path
   (`lane/<id>/volume`, `rack/<id>/pitch`, `insert/<lane>/<slot>/<param>`),
   evaluated per block by the Web engine first, then the native one.

### 2.12 Project serialization

1. **What**: save/load the document.
2. **Data**: `.lynx` versioned JSON (`ProjectFile.cpp`), plus autosave and
   backups.
3. **Interaction**: save/open/revert/export with samples.
4. **Communication**: serializer reads the Song.
5. **Flow**: none (control path).
6. **Cashout today**: opaque project JSON stored in SQLite, no schema
   version beyond `version: 1`, no autosave, no migration code.
7. **Gap**: versioned schema, migrations, autosave/recovery, backup rotation,
   missing-media handling.
8. **Planned**: `ProjectSchema` with `version` and a migration chain
   (`migrateProject`), autosave to localStorage + recovery prompt.

### 2.13 Project import/export

1. **What**: interchange with FL Studio, Live, DAWproject, and others.
2. **Data**: imported into the same Song with a report.
3. **Interaction**: import dialog, report of approximations.
4. **Communication**: importer -> Song.
5. **Flow**: file -> model -> playback.
6. **Cashout today**: none (the LYNX-backed bridge was removed).
7. **Gap**: all of it.
8. **Planned**: a Cashout-owned `.flp` reader (format-level, original code)
   that imports tempo, channels, sample paths and pattern notes into the
   Cashout project, with an explicit import report. No rendering through
   another DAW.

### 2.14 Plugin hosting

1. **What**: VST3/CLAP hosting with scanning and isolation.
2. **Data**: `PluginRef` (path, state, parameters), `EffectSlot`.
3. **Interaction**: scan, browse, insert, open editor, automate.
4. **Communication**: host runs plugins; sandbox optionally separate process.
5. **Flow**: plugin in the insert chain.
6. **Cashout today**: VST3 inventory + out-of-process editor/processor
   (`backend/app/plugins.py`, `plugin_host.py`, `host/main.cpp`); live VST3
   inserts in the native engine (SDK not vendored here).
7. **Gap**: CLAP, parameter automation from UI, sandbox scanning UI.
8. **Planned**: keep VST3; expose slot parameters through the engine protocol;
   CLAP only when a real implementation exists.

### 2.15 Audio rendering

1. **What**: real-time and offline rendering.
2. **Data**: `RackRenderer`, `RenderAhead`, worker pool.
3. **Interaction**: transport, export dialog.
4. **Communication**: audio thread reads snapshot; workers render channels.
5. **Flow**: voices -> channel -> mixer layers -> master.
6. **Cashout today**: native mixer render (`mixer.cpp:195-314`) and Web
   offline render (`timelineEngine.renderTimeline`).
7. **Gap**: one render path that includes instruments and automation.
8. **Planned**: extend the native mixer with instrument voices and a pattern
   scheduler; offline render to WAV from the same code.

### 2.16 Audio device handling

1. **What**: opening drivers and delivering callbacks.
2. **Data**: JUCE `AudioDeviceManager` + LYNX ASIO driver.
3. **Interaction**: settings dialog.
4. **Communication**: device callback -> engine.
5. **Flow**: driver -> callback -> engine.
6. **Cashout today**: WASAPI shared/exclusive, event-driven, MMCSS, buffer
   and latency reporting (`device.cpp`).
7. **Gap**: input path, ASIO, device-change robustness.
8. **Planned**: preserve WASAPI ownership; add input capture later.

### 2.17 Multiplayer

1. **What**: live collaborative editing.
2. **Data**: entities with uids; patches; proposals/commits.
3. **Interaction**: host/join, permissions, presence, chat.
4. **Communication**: WebSocket relay; encrypted frames.
5. **Flow**: control path only, never audio.
6. **Cashout today**: host-authoritative per-lane patches over WS, token,
   presence, chat, transport (`collab.py`, `stores/collab.ts`).
7. **Gap**: reconnect/replay, permissions, entity-level conflict handling.
8. **Planned**: add sequence numbers, a bounded replay buffer and a snapshot
   on reconnect; keep the existing protocol otherwise.

### 2.18 Undo / redo

1. **What**: editing history.
2. **Data**: Song snapshots with copy-on-write; per-user session history.
3. **Interaction**: Ctrl+Z/Y, history window.
4. **Communication**: UI-only.
5. **Flow**: none.
6. **Cashout today**: JSON snapshot stack, 30 steps (`stores/editor.ts`).
7. **Gap**: named steps, coalescing during drags, memory bounds for large
   projects.
8. **Planned**: keep snapshots (simple and correct), add gesture coalescing
   and a cap based on serialized size.

### 2.19 Editing operations

1. **What**: the verbs every editor shares - split, duplicate, paste, quantize.
2. **Data**: operate on model entities.
3. **Interaction**: menus, shortcuts, tools.
4. **Communication**: mutate the model, then snapshot.
5. **Flow**: none.
6. **Cashout today**: clip and rack-note operations, undoable.
7. **Gap**: pattern-level operations, automation, multi-clip.
8. **Planned**: move shared verbs into model helpers so every editor uses the
   same implementation.

### 2.20 UI interaction patterns

1. **What**: how the DAW is operated - windows, docks, tools, shortcuts.
2. **Data**: none.
3. **Interaction**: FL-style window strip (F5-F9), dock, tools rail.
4. **Communication**: none.
5. **Flow**: none.
6. **Cashout today**: pinned chrome, resizable dock, tools rail, FL shortcuts,
   bilingual UI, hardware-rack visual language.
7. **Gap**: window management for the piano roll as a separate window,
   multi-monitor, accessibility.
8. **Planned**: preserve the identity and layout language; add keyboard
   navigation and ARIA labels without changing the look.

---

## 3. Feature-parity matrix

Legend: **C** complete, **P** partial, **N** not implemented, **X** not
planned (deliberately), **R** reference-only in LYNX.

| # | Capability | LYNX | Cashout before | Cashout now | Next action |
|---|---|---|---|---|---|
| 1 | Song model with patterns | C | N | C (multi-pattern rack) | pattern clips |
| 2 | Playlist tracks | C | C (lanes) | C | pattern clips |
| 3 | Channel Rack | C | P | C (patterns, steps/notes, swing, velocity, enable, order) | channel groups |
| 4 | Piano Roll | C | P | C (multi-select, scale, chords, tools, MIDI, lanes) | slide/porta, MIDI input |
| 5 | Playlist clips | C | P (audio only) | P (audio + gain/mute/fades/menu) | pattern & automation clips |
| 6 | Mixer | C | P | P (Web inserts + native strips) | unify on native |
| 7 | Routing/sends/sidechain | C | N | N | mixer graph |
| 8 | Instruments | C | N (sampler only) | N | instrument interface + synth |
| 9 | Effects (native) | C | P (mastering/VST3) | P | native effect registry |
| 10 | Automation | C | N | N | automation lanes |
| 11 | MIDI import/export | C | N | C (Piano Roll) | MIDI devices |
| 12 | MIDI device input | C | N | N | Web MIDI + engine input |
| 13 | Recording | C | P (mic take) | P | takes, monitoring, MIDI rec |
| 14 | Plugin hosting | C | P (VST3) | P | parameter automation |
| 15 | Project serialization | C | P | P (versioned schema + migrations) | missing media |
| 16 | Autosave/recovery | C | N | C (autosave + recovery prompt) | backup rotation |
| 17 | Undo/redo | C | P | P | coalescing, sizing |
| 18 | Multiplayer | C | C | C | reconnect, permissions |
| 19 | Project import (.flp) | C | N | N | Cashout-owned FLP reader |
| 20 | Project export (.flp) | C | N | N | later |
| 21 | Native audio device | C | C (WASAPI) | C | input |
| 22 | Native sequencer | C | N | N | scheduler into the engine |
| 23 | Offline render | C | C | C | render through instruments |
| 24 | Editions | N | N | C | producer/complete payloads |
| 25 | Visual identity | R | C | C | preserve |

---

## 4. Migration risks

| Risk | Impact | Mitigation |
|---|---|---|
| Two audio engines disagree | Mixer state differs live vs export | Document which is authoritative per operation; share project settings; no third graph |
| Project schema change loses data | User projects | Optional fields only; migrations tested on old fixtures; never drop unknown keys |
| Removing the LYNX bridge removes FLP import | Feature loss | Recorded honestly; native reader on the roadmap |
| Native engine changes glitch audio | Dropouts | Fixed-capacity queues, no allocation in the callback, offline render tests |
| AI boundary touched by edition routing | Protected systems | Only `main.py` mounts routers conditionally; isolation hash test |
| UI revamp erases identity | Product loss | Intro untouched; palette/typography/rack language preserved; screenshots as reference |
| Scope exceeds one session | Half-finished features | Status table per feature; nothing marked complete without a test |

---

## 5. Execution order

1. **Phase 0** (this document): audit, parity, dependency removal. Done.
2. **Phase 1**: project schema v2 + migrations + autosave; rack patterns;
   native scheduler skeleton.
3. **Phase 2**: pattern clips, automation lanes, MIDI input.
4. **Phase 3**: mixer routing, native effects.
5. **Phase 4**: instruments, recording.
6. **Phase 5**: project reliability.
7. **Phase 6**: multiplayer hardening.
8. **Phase 7**: performance benchmarks.
9. **Phase 8**: packaging.

---

## 5.1 What this session actually implemented

| Item | Status |
|---|---|
| LYNX runtime dependency removed (bridge, route, renderer, build steps, payload) | Complete and verified: no `lynx` reference remains in runtime source |
| Project schema v2 with migrations (v1 projects preserved, unknown keys kept) | Complete, 6 unit tests |
| Autosave + crash-recovery prompt | Complete, 5 unit tests |
| Multi-pattern Channel Rack (capture/activate/duplicate/delete/rename/colour) | Complete, 4 unit tests |
| Native mixer stale-scratch fix (inserts in slots other than 0) | Complete; engine rebuilt |
| Native pattern sequencer in the engine | Not implemented |
| Instruments / automation / mixer routing | Not implemented |
| Producer and Complete installers | Blocked: AI runtime payload absent on this machine |

Test totals after the session: 25 frontend unit tests, edition checks, AI
isolation (66 files), locale parity (1309 strings), `vue-tsc` clean, Vite
build, native engine build. The Core installer is 32.8 MB.

## 6. Licensing and provenance
- Cashout Studio is AGPL-3.0 (`LICENSE`).
- LYNX-SHARE is AGPL-3.0 and is used **as a reference only** in this
  correction: no LYNX source file is copied, adapted or compiled into
  Cashout. The `.flp` format facts come from the publicly documented format
  and independent analysis; any reader will be written from scratch with an
  explicit provenance note.
- Concepts taken from LYNX (snapshot-based audio handoff, host-ordered
  replication, tick-based song model) are general architectural ideas,
  implemented independently in Cashout's own code and languages.
- Third-party components shipped with Cashout are listed in
  `docs/THIRD_PARTY_NOTICES.md`.
