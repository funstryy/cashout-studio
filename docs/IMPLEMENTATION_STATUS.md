# Implementation status

Cashout Studio 2.0.0, 2026-12-09. Statuses: **complete and tested**,
**implemented, not fully tested**, **partial**, **not implemented**,
**blocked**.

| Feature | Status | Evidence / remaining work |
|---|---|---|
| FLP reader reused from LYNX | **Complete and tested** | vendored unmodified, builds into `cashout_engine.exe`; fixture FLP read (2 channels, 8 notes, 1 arrangement item) |
| FLP import endpoint | **Complete and tested** | `POST /api/import/flp` HTTP 200, project 2 created, sample imported as track 1, 4 notes in the active pattern, 1 lane |
| FLP import UI | **Complete and tested** | projects page card, `vue-tsc` clean |
| FLP import report | **Complete** | stored in `project.importReport`, returned by the API |
| Reuse inventory / provenance docs | **Complete** | `docs/LYNX_SOURCE_REUSE_INVENTORY.md`, `docs/SOURCE_PROVENANCE.md` |
| Rebranding audit | **Complete** | `docs/REBRANDING_AUDIT.md`; favicon, package name and version fixed |
| Design system documentation | **Complete (documentation)** | `docs/CASHOUT_DESIGN_SYSTEM.md` |
| Full 22-area UI redesign | **Partial** | rack, roll, mixer, playlist, projects page extended; settings/dialogs/onboarding not redesigned |
| Project schema v2 + migrations | **Complete and tested** | 6 unit tests |
| Autosave / recovery | **Complete and tested** | 5 unit tests + editor wiring |
| Multi-pattern Channel Rack | **Complete and tested** | 4 unit tests |
| Piano Roll editing | **Complete and tested** | multi-select, tools, scale, chords, strum, arp, ghosts, pan/pitch lanes, MIDI I/O; 10 unit tests total |
| Piano Roll slide/portamento | **Not implemented** | needs sampler glide support |
| Playlist pattern clips | **Not implemented** | requires clip kinds in the project model |
| Playlist automation clips | **Not implemented** | automation model first |
| Mixer live inserts | **Implemented, not fully tested** | Web Audio chain built and editable; no automated audio test |
| Mixer routing / sends / sidechain | **Not implemented** | |
| Native instruments / synth | **Not implemented** | LYNX instruments classified as a large adaptation |
| Native effects registry | **Not implemented** | |
| VST3 hosting | **Partial** | existing host kept; parameter automation from the UI missing |
| CLAP hosting | **Not implemented** | no real implementation exists, so none is advertised |
| MIDI devices / recording | **Not implemented** | |
| Audio recording / monitoring | **Partial** | microphone takes only |
| Native sequencer in the engine | **Not implemented** | LYNX scheduler is the reference |
| Multiplayer | **Complete (existing)** | preserved from Cashout; reconnect/permissions not added |
| Editions | **Partial** | Core installer built; Producer/Complete **blocked** (AI runtime absent on this machine) |
| Benchmarks | **Not implemented** | no numbers are claimed |
| Screenshots / GitHub assets | **Not implemented** | plan in `docs/GITHUB_PRESENTATION.md` |
| AI systems | **Protected, unchanged** | 66 files verified by hash |

## Test summary

- `vue-tsc`: clean.
- Vitest: 25 passed (4 files).
- Python unittest: 5 passed (FLP mapping).
- Native engine: builds (`cashout_engine.exe`, `flp_fixture.exe`).
- FLP import over HTTP: verified end to end.
- AI isolation: passes (66 files).
- Locale parity: 1313 strings.
- Edition tests: pass.
- Core installer (V2.0.0): `CashoutStudio-2.0.0-core.exe`, **32.8 MB** (payload 40.4 MB).
  Producer and Complete are blocked by the absent AI runtime payload.
