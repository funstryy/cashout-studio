# LYNX source reuse inventory

Reference: `C:\Users\lucyn\Desktop\Cashout Studio 2.0\LYNX-SHARE-main`
(LYNX-SHARE, AGPL-3.0). Cashout: `Cashout Studio V2.0.0`.

Classifications: **Direct reuse**, **Adaptation**, **Refactor**,
**Replacement**, **Cashout retained**, **New implementation**,
**Incompatible**.

| Component | LYNX source | Function | Dependencies | Cashout equivalent | Strategy | Risks | Status |
|---|---|---|---|---|---|---|---|
| FLP reader | `src/flp/Flp.cpp`, `Flp.h` | Parses FL Studio projects into a full model | std only (C++20 `std::span`) | none | **Direct reuse**, vendored unmodified | FLP format variants; large files | **Integrated**: compiled into `cashout_engine.exe` via the `cashout_flp` C++20 library; tested with a generated FLP |
| FLP writer | `src/flp/FlpWrite.cpp`, `FlpWrite.h` | Writes FL Studio 2026 projects | std only | none | **Direct reuse** | not used at runtime | **Integrated for tests** (the fixture generator); not exposed in the product |
| Neutral FLP JSON | - | Cashout's description of a parsed project | flp | - | **New implementation** (`engine/src/flp_import.cpp`) | field drift | **Complete and tested** |
| FLP -> Cashout project | - | Maps the neutral document into `TimelineProject` | - | - | **New implementation** (`backend/app/flp_project.py`) | approximate mixer/pitch values | **Complete, 5 unit tests + HTTP end-to-end** |
| Song model | `src/core/Song.h` | Full DAW document | many core files | `TimelineProject` (Vue/JSON) | **Replacement**: Cashout has its own, simpler model | feature loss | Cashout retained; LYNX used as the feature reference |
| Scheduler | `src/core/Scheduler.*` | Sample-accurate events, no allocation | core | Web Audio look-ahead scheduler | **Adaptation later** | native integration | Not implemented in this session |
| Rack renderer | `src/core/RackRenderer.*` | Chunked multi-threaded rendering | core | Cashout mixer + Web engine | **Incompatible as a drop-in** (threading/device model) | two engines | Not integrated |
| Built-in instruments | `src/core/Instruments.*`, `Slayer`, `Kepler`, ... | Full synth/sampler set | core + third_party | sampler only | **Adaptation** (large) | licensing is fine (AGPL), effort is large | Not implemented |
| Built-in effects | `src/core/Effects.*` | Effect set | core | mastering + Web primitives | **Adaptation** | large | Not implemented |
| Plugin host | `src/engine/PluginHost.*`, `ClapFormat` | VST3/CLAP hosting, sandbox | JUCE | VST3 host (`host/`, `engine/src/vst_insert.cpp`) | **Cashout retained**; LYNX as design reference | JUCE dependency; no portable LYNX VST3 source | Cashout VST3 host kept - see `docs/LYNX_VST3_AUDIT.md` |
| Audio device | `src/engine/AudioEngine.*` | JUCE device + ASIO | JUCE | WASAPI engine | **Incompatible**: Cashout owns its device | duplicate device owner | Cashout retained |
| Project file | `src/engine/ProjectFile.*` | `.lynx` versioned JSON | engine | SQLite project JSON + schema v2 | **Cashout retained** | migration | Cashout's format is authoritative |
| MIDI import | `src/core/MidiImport.*` | MIDI parsing | core | `midiFile.ts` (Cashout) | **Replacement** | - | Cashout's implementation retained |
| MIDI devices | `src/engine/*Midi*` | Device input | JUCE/WinMM | none | **New implementation** later | - | Not implemented |
| Multiplayer | `src/core/LiveSession.*`, `server/` | Encrypted host-ordered replication | monocypher | Cashout collab WS | **Cashout retained**; LYNX as design reference | - | Cashout multiplayer preserved |
| Undo/redo | `SessionHistory`, snapshots | Edit history | core | JSON snapshot stack | **Cashout retained** | memory | Cashout's kept |
| UI | `src/ui/`, `src/Main.cpp` | JUCE interface | JUCE | Vue UI | **Incompatible**: identity must stay Cashout's | - | Not copied |
| Tests | `tests/` | Core test suite | lynx_core | Vitest + unittest | **Reference** | - | Cashout has its own |
| Third-party (`pocketpy`, `ysfx`, `lame`, `wavpack`, `vorbis`, ...) | `third_party/` | Support libraries | - | not needed by the FLP reader | **Not integrated** | - | The reused FLP files need none of them |

## Summary

Reused as actual source: the FLP reader/writer (4 files, unmodified,
AGPL-3.0, provenance in `engine/third_party/lynx_flp/README.md`). Everything
else in this session is either Cashout's own implementation or a documented
decision not to integrate. No LYNX application code, UI or engine is shipped,
and no LYNX runtime is required.
