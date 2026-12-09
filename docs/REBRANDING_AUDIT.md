# Rebranding audit

Scan: all `.py .ts .vue .html .cpp .h .iss .json .svg` in `backend/`,
`frontend/src`, `frontend/public`, `engine/`, `host/`, `installer/`
(2026-12-09, excluding `node_modules` and build trees).

Categories: **1** user-facing branding · **2** legal attribution · **3**
internal technical identifier · **4** development provenance · **5**
historical compatibility · **6** unnecessary.

| Occurrence | Category | Action |
|---|---|---|
| Window/app title "Cashout Studio" (`run_desktop.py`, `index.html`) | 1 | Already Cashout; verified |
| Installer `AppName` / `AppPublisher` / `AppURL` | 1 | Already Cashout (`funstryy/cashout-studio`); verified |
| Sidebar brand plate, logo, About page | 1 | Already Cashout; verified |
| Favicon (`frontend/public/favicon.svg`) | 1 | **Changed**: it still drew a purple "R" from an earlier product name; now the Cashout mark |
| `frontend/package.json` name `remiqora-frontend`, version `0.0.0` | 1 | **Changed** to `cashout-studio-frontend` 2.0.0 |
| Installer/product version `0.1.0` | 1 | **Changed** to `2.0.0` |
| `NOTICE`, `docs/THIRD_PARTY_NOTICES.md`, `docs/SOURCE_PROVENANCE.md` | 2 | LYNX-SHARE attribution and AGPL notice preserved |
| `engine/third_party/lynx_flp/README.md` | 2/4 | Origin, license and upstream path recorded |
| `flp::` namespace, `lynx_flp` source folder, `cashout_flp` target | 3 | Kept: renaming reused source identifiers would make provenance harder, and they are not user-facing |
| Comments in `flp_import.*`, `flp_project.py`, `routes_import.py`, `main.cpp`, `flp_fixture.cpp` | 4 | Kept: they state where the reader came from, which the license expects |
| `docs/DAW_INTEGRATION_AUDIT.md`, `docs/DAW_ARCHITECTURE_2.md` LYNX references | 5 | Kept: architecture history |
| `docs/LYNX_SOURCE_REUSE_INVENTORY.md`, `docs/CASHOUT_ENGINE_INTEGRATION.md` | 4 | New; required documentation |

## Result

- No LYNX product name, logo, icon, splash or installer branding is present in
  the user-facing application.
- No global string replacement was performed.
- Legal attribution is preserved in repository documentation and in the
  vendored source folder's README.
- Internal identifiers of the reused source were kept.

## Not done

The broader identity items from the guide (new social preview, release
graphics, wiki) need the GitHub-side settings and new captures; see
`docs/GITHUB_PRESENTATION.md`.
