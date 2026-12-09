# Third-party notices

Cashout Studio is distributed under the GNU Affero General Public License
v3.0 (`LICENSE`). Components remain under their own licenses, listed here.

## LYNX-SHARE (reference only)

- Project: LYNX-SHARE, https://github.com/Ka1-S/LYNX-SHARE
- License: GNU Affero General Public License v3.0
- LYNX-SHARE is used as an **architectural and functional reference**. No
  LYNX source code is compiled into or shipped with Cashout Studio, and no
  LYNX binary is required at build time or run time. LYNX-SHARE is an
  independent project; its authors do not endorse Cashout Studio.

Cashout Studio is distributed under the GNU Affero General Public License
v3.0 (`LICENSE`), the same license family as the reference project.

## Cashout Studio's own dependencies

| Component | License |
|---|---|
| Vue 3, Pinia, vue-router, vue-i18n, Vite, Tailwind CSS | MIT |
| @breezystack/lamejs | LGPL-3.0 |
| FastAPI, uvicorn, pydantic, httpx, starlette | MIT / BSD (per project) |
| pywebview | BSD-3-Clause |
| NumPy | BSD-3-Clause |
| psutil | BSD-3-Clause |

## Optional native components

| Component | License |
|---|---|
| VST 3 SDK (when the native engine or host is built with VST3) | GPLv3 option of Steinberg's dual license |
| ASIO SDK (when an ASIO build is made) | GPLv3 option of Steinberg's dual license |

## AI engines and models

The AI engines (ACE-Step, audio.cpp/YuE2, Demucs) and their model weights are
separate third-party works with their own licenses, described in `README.md`
and `external/patches/README.md`. They are not part of this repository.
