# LYNX-SHARE FLP reader/writer (vendored source)

Origin: https://github.com/Ka1-S/LYNX-SHARE
Files: `flp/Flp.cpp`, `flp/Flp.h`, `flp/FlpWrite.cpp`, `flp/FlpWrite.h`
License: GNU Affero General Public License v3.0 (see the repository root
`LICENSE`). Copyright belongs to the LYNX-SHARE authors.

These files are incorporated as source, not as a runtime dependency, so
Cashout can read and write FL Studio projects on its own. They are
unmodified. Cashout's own integration code lives in
`engine/src/flp_import.cpp` and calls only the public `flp::` API.

They are compiled as part of Cashout's native engine through a separate
C++20 static library (`cashout_flp`), because the FLP headers use
`std::span`; the engine itself stays C++17 and sees only a plain C API.

If these files are ever updated, re-copy from LYNX-SHARE and note the
upstream revision here. Do not edit them locally: put Cashout-specific
behaviour in `engine/src/flp_import.cpp` instead.
