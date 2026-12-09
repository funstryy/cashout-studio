# Cashout engine integration

## Decision

Cashout keeps **one authoritative real-time engine**: its own WASAPI engine
(`cashout_engine.exe`). LYNX's engine is not embedded as a second device
owner. The LYNX DAW sources are reused *inside Cashout's engine* where they
are self-contained and valuable - currently the FL Studio project reader.

## Architecture

```
cashout_engine.exe  (C++17)
├── device.cpp / mixer.cpp / dsp.cpp / mastering.cpp   Cashout, WASAPI, real-time
├── main.cpp                                          TCP JSON-lines command server
│      └── cmd: importFlp
├── flp_import.cpp        (C++20)  Cashout's neutral-JSON exporter
└── cashout_flp  (C++20 static library)
       ├── third_party/lynx_flp/flp/Flp.cpp        LYNX-SHARE, unmodified (AGPL-3.0)
       └── third_party/lynx_flp/flp/FlpWrite.cpp   LYNX-SHARE, unmodified (test fixture)

FastAPI backend
└── /api/import/flp  ->  native engine call  ->  flp_project.py  ->  Cashout project
```

The C++20/FLP boundary is deliberate: the FLP headers use `std::span`, while
the engine is C++17. `flp_import.h` is a plain C interface, so the engine never
sees an FLP type.

## Reused source

| File | Origin | Modifications |
|---|---|---|
| `flp/Flp.cpp`, `flp/Flp.h` | LYNX-SHARE `src/flp/` | none |
| `flp/FlpWrite.cpp`, `flp/FlpWrite.h` | LYNX-SHARE `src/flp/` | none (test fixture only) |

Attribution and the upstream license are recorded in
`engine/third_party/lynx_flp/README.md`, in `docs/SOURCE_PROVENANCE.md` and in
`docs/THIRD_PARTY_NOTICES.md`.

## Retained Cashout components

- WASAPI device ownership and MMCSS audio thread.
- Mixer, mastering, DSP, capture.
- VST3 host process.
- Project model and SQLite library.
- Multiplayer.

## Removed obsolete systems

- The former LYNX runtime bridge, `lynx_render.exe` and its packaging (removed
  in `e6909cc`, before this build).

## Threading and processing model

Import is a control-path command: the engine's TCP server parses the FLP on a
worker thread (the command handler), writes JSON, and returns. The audio
callback is untouched; no device needs to be open. The backend runs the engine
call in a thread pool and the mapping in the request handler.

## Project integration

`flp_project.py` produces a schema-v2 `TimelineProject`:

- Rack channels from sampler channels with a resolvable sample (the sample is
  copied into the Cashout library and referenced by its track URL).
- One rack pattern per FL pattern, with notes keyed by rack channel.
- One lane per used/named FL playlist track, with FL mixer volume/pan mapped
  onto Cashout channel settings.
- Audio channel clips become audio clips; pattern clips are reported, not
  placed (the Playlist does not have pattern clips yet).
- An `importReport` is stored in the project and returned by the API.

## Known limitations

- Pattern clips are not placed on the playlist.
- FL plugin state, automation clips and controller links are not imported.
- Mixer volume/pan and fine pitch are approximations (documented in the report).
- Audio clip trim offsets are not applied.
- Instrument channels (non-sampler) are skipped: Cashout has no native synth
  instrument yet.
