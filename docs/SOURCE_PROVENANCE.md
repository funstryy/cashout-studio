# Source provenance

## Cashout Studio

- Original code: Copyright (c) 2026 Alexander Diienno (Cashout Pt.5, funstryy).
- License: AGPL-3.0 (`LICENSE`).

## LYNX-SHARE source reused

- Project: LYNX-SHARE, https://github.com/Ka1-S/LYNX-SHARE
- License: AGPL-3.0.
- Copyright: the LYNX-SHARE authors.

| File in Cashout | Original | Modifications |
|---|---|---|
| `engine/third_party/lynx_flp/flp/Flp.cpp` | `src/flp/Flp.cpp` | none |
| `engine/third_party/lynx_flp/flp/Flp.h` | `src/flp/Flp.h` | none |
| `engine/third_party/lynx_flp/flp/FlpWrite.cpp` | `src/flp/FlpWrite.cpp` | none |
| `engine/third_party/lynx_flp/flp/FlpWrite.h` | `src/flp/FlpWrite.h` | none |

New Cashout code around them:

- `engine/src/flp_import.cpp`, `engine/src/flp_import.h` - neutral JSON export.
- `engine/tests/flp_fixture.cpp` - test fixture generator.
- `backend/app/flp_project.py` - mapping into Cashout's project model.
- `backend/app/api/routes_import.py` - the HTTP endpoint.

The reused files depend only on the C++ standard library; none of LYNX's
third-party libraries is needed or shipped for them.

## Design reference

LYNX-SHARE was also studied for its DAW architecture (snapshot-based audio
handoff, tick-based song model, host-ordered session replication). Those are
general concepts implemented independently in Cashout's own code; no LYNX UI
or engine code was copied for them.

## Corresponding source

Cashout is itself AGPL-3.0, and its source (including the reused FLP files
with their notices) is the corresponding source for any binary distribution.
See `docs/THIRD_PARTY_NOTICES.md`.
