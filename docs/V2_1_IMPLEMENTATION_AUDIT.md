# Cashout Studio 2.1 implementation audit

Date: 2026-12-09. Baseline: `e52fd1d` (V2.0.0), branch `feature/cashout-studio-2.1`.

| Subsystem | Source | Status | Missing | Priority |
|---|---|---|---|---|
| WASAPI device + transport | `engine/src/device.cpp` | Complete | input capture | - |
| Mixer (tracks, clips, inserts, master) | `engine/src/mixer.cpp` | Complete | routing, sends, sidechain | 3 |
| Native sequencer | - | **Missing** | everything; tempo is stored but unused | **1** |
| Instruments / voices | - | **Missing** | sampler voices, synth, registry | **2** |
| Effects registry | `engine/src/mastering.cpp`, VST3 inserts | **Missing** | native effect registry and chain | 3 |
| Automation | - | **Missing** | model, evaluation, clips | 3 |
| MIDI devices / recording | `frontend/src/audio/midiFile.ts` (file I/O only) | **Missing** | device abstraction, input, recording | 4 |
| Playlist pattern/automation clips | `frontend/src/audio/timelineTypes.ts` | **Missing** | clip kinds | 3 |
| VST3 host | `host/main.cpp`, `engine/src/vst_insert.cpp` | Partial | parameter automation, SDK not vendored | 4 |
| Project serialization | `frontend/src/audio/projectSchema.ts` | Partial | engine-side state, instruments, automation | 3 |
| FLP import | `engine/third_party/lynx_flp`, `backend/app/flp_project.py` | Complete for the documented subset | plugin state, pattern clips | - |
| Editions | `backend/app/edition.py`, `installer/` | Partial | Producer/Complete payloads (blocked) | - |
| UI areas (22) | `frontend/src/` | Partial | full redesign | 5 |
| Screenshots / GitHub presentation | `docs/` | Missing | real captures | 6 |

## Dependencies between the missing systems

```
sequencer ──► instruments ──► effects registry ──► mixer routing ──► automation
     │                                                            │
     └──────────────────── pattern clips ◄────────────────────────┘
MIDI input ──► sequencer (recording)
```

The sequencer has to exist before instruments can be scheduled, before
automation has a transport to follow, and before pattern clips can play. That
is why it is the first milestone.

## Constraints

- Audio callback: no allocation, locks, disk or network (already the engine's rule).
- One device owner: the WASAPI engine.
- AI files protected (62 hashed sources).
- Project compatibility: schema v2 with migrations and unknown-key preservation.
