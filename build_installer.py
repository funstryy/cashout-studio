#!/usr/bin/env python3
"""Builds the Cashout Studio installers, one per edition.

    Core      the DAW and multiplayer - no AI runtime at all
    Producer  Core + stem separation + Treblo
    Complete  Producer + every existing AI tool

Each edition is staged into its own payload and compiled into its own
installer, so the edition is a real difference in what is installed, not a
switch that hides tabs. What a component contains is decided here; the Inno
Setup script only maps payload folders onto the components it offers.

The ~13 GB of model weights are deliberately not here. They stay in the
existing, separate AI installation design - this script never downloads
anything, and packaging never runs an AI setup script.

Usage:
    python build_installer.py --edition core
    python build_installer.py --edition all --skip-app
    python build_installer.py --edition producer --manifest-only
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
DIST_DIR = ROOT / "CashoutStudio"
BUILD_DIR = ROOT / "build" / "installer_payload"
OUTPUT_DIR = ROOT / "build" / "installer"
INSTALLER_SCRIPT = ROOT / "installer" / "cashout-studio.iss"
LICENSE_FILE = ROOT / "LICENSE"
VERSION = "2.1.0"

YUE2_BUILD_DIR = "windows-vulkan-release"
AUDIOCPP_DIR = ROOT / "external" / "audio.cpp"
# Only what the app actually launches - the source checkout also holds build
# trees and 13 GB of weights, none of which belong in an installer.
ENGINE_BINARIES = ("audiocpp_server.exe", "audiocpp_cli.exe")
FFMPEG_BINARIES = ("ffmpeg.exe", "ffprobe.exe")
# Written by build_dist.py but owned by the running app afterwards.
APP_RUNTIME_DIRS = ("data", "logs")

sys.path.insert(0, str(ROOT / "backend"))
from app.edition import EDITIONS, FEATURES, write_manifest  # noqa: E402


def needs_ai_runtime(edition: str) -> bool:
    return "ai_generation" in FEATURES[edition] or "separation" in FEATURES[edition]


def needs_ffmpeg(edition: str) -> bool:
    return edition != "core"


def find_iscc() -> Path:
    candidates = [
        Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Inno Setup 6" / "ISCC.exe",
        Path(r"C:\Program Files (x86)\Inno Setup 6\ISCC.exe"),
        Path(r"C:\Program Files\Inno Setup 6\ISCC.exe"),
    ]
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    found = shutil.which("ISCC")
    if found:
        return Path(found)
    raise SystemExit(
        "Inno Setup's compiler (ISCC.exe) was not found.\n"
        "Install it with:  winget install --id JRSoftware.InnoSetup"
    )


def find_ffmpeg_bin_dir() -> Path | None:
    """The folder holding ffmpeg.exe - from .env if it's set there, otherwise
    wherever it is on PATH."""
    env_file = ROOT / "backend" / ".env"
    if env_file.exists():
        for line in env_file.read_text(encoding="utf-8", errors="replace").splitlines():
            key, _, value = line.partition("=")
            if key.strip() == "FFMPEG_BIN_DIR" and Path(value.strip()).is_dir():
                return Path(value.strip())
    found = shutil.which("ffmpeg")
    return Path(found).parent if found else None


def stage_app(dest: Path) -> None:
    print(f"\n== Staging app from {DIST_DIR} ==")
    if not (DIST_DIR / "CashoutStudio.exe").exists():
        raise SystemExit(f"{DIST_DIR / 'CashoutStudio.exe'} not found - run build_dist.py first.")
    dest.mkdir(parents=True, exist_ok=True)
    for item in DIST_DIR.iterdir():
        # The install must start with an empty library and a fresh .env, not
        # with whatever this build machine happens to have accumulated - and
        # .env in particular holds absolute paths that mean nothing elsewhere.
        if item.name in APP_RUNTIME_DIRS or item.name == ".env":
            continue
        target = dest / item.name
        if item.is_dir():
            shutil.copytree(item, target, dirs_exist_ok=True)
        else:
            shutil.copy2(item, target)
        print(f"  {item.name}")


def stage_engines(payload: Path, edition: str) -> None:
    if not needs_ai_runtime(edition):
        print("\n== AI runtime: not part of this edition ==")
        return
    print("\n== Staging engine binaries and model specs ==")
    bin_src = AUDIOCPP_DIR / "build" / YUE2_BUILD_DIR / "bin"
    bin_dest = payload / "engines" / "audio.cpp" / "build" / YUE2_BUILD_DIR / "bin"
    bin_dest.mkdir(parents=True, exist_ok=True)
    for name in ENGINE_BINARIES:
        source = bin_src / name
        if not source.exists():
            raise SystemExit(
                f"{source} not found - build audio.cpp first (setup_models.ps1).\n"
                f"The {edition} edition genuinely includes the AI runtime, so it is not "
                "produced without it."
            )
        shutil.copy2(source, bin_dest / name)
        print(f"  {name}")

    # audiocpp_server resolves model_specs/ relative to its working directory,
    # which is the engine folder - without these it cannot load anything.
    specs_src = AUDIOCPP_DIR / "model_specs"
    specs_dest = payload / "engines" / "audio.cpp" / "model_specs"
    if not specs_src.is_dir():
        raise SystemExit(f"{specs_src} not found - clone audio.cpp first (setup_models.ps1).")
    shutil.copytree(specs_src, specs_dest, dirs_exist_ok=True)
    print(f"  model_specs/ ({len(list(specs_dest.glob('*.json')))} specs)")

    # So a fresh install has somewhere obvious for the weights to land.
    (payload / "engines" / "audio.cpp" / "models").mkdir(parents=True, exist_ok=True)


def stage_ffmpeg(payload: Path, edition: str) -> None:
    if not needs_ffmpeg(edition):
        print("\n== ffmpeg: not part of this edition ==")
        return
    print("\n== Staging ffmpeg ==")
    source_dir = find_ffmpeg_bin_dir()
    if not source_dir:
        raise SystemExit(
            "ffmpeg not found. Install it (setup_prereqs.ps1) or set FFMPEG_BIN_DIR in backend/.env."
        )
    dest = payload / "ffmpeg" / "bin"
    dest.mkdir(parents=True, exist_ok=True)
    for name in FFMPEG_BINARIES:
        source = source_dir / name
        if not source.exists():
            raise SystemExit(f"{source} not found.")
        shutil.copy2(source, dest / name)
        print(f"  {name} ({source.stat().st_size // (1024 * 1024)} MB)")


def directory_size(path: Path) -> int:
    return sum(f.stat().st_size for f in path.rglob("*") if f.is_file())


def sign_binary(path: Path, sign_command: str) -> None:
    """Sign a PE binary using a configured Authenticode command template."""
    if not sign_command or not path.is_file():
        return
    cmd = shlex.split(sign_command.replace("{file}", str(path)), posix=False)
    print(f"  signing {path.name}...")
    subprocess.run(cmd, check=True)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def stage_edition(edition: str, sign_command: str = "") -> Path:
    payload = BUILD_DIR / edition
    if payload.exists():
        shutil.rmtree(payload)
    payload.mkdir(parents=True)
    stage_app(payload / "app")
    if sign_command:
        sign_binary(payload / "app" / "CashoutStudio.exe", sign_command)
        sign_binary(payload / "app" / "cashout_engine.exe", sign_command)
    # The running app reads this to know which features it was installed with.
    write_manifest(payload / "app", edition)
    stage_engines(payload, edition)
    stage_ffmpeg(payload, edition)
    return payload


def compile_installer(payload: Path, edition: str) -> Path:
    iscc = find_iscc()
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    print(f"\n== Compiling the {edition} installer with {iscc} ==")
    subprocess.run(
        [
            str(iscc),
            f"/DPayloadDir={payload}",
            f"/DOutputDir={OUTPUT_DIR}",
            f"/DAppVersion={VERSION}",
            f"/DLicenseFile={LICENSE_FILE}",
            f"/DEdition={edition}",
            str(INSTALLER_SCRIPT),
        ],
        check=True,
    )
    installer = OUTPUT_DIR / f"CashoutStudio-{VERSION}-{edition}.exe"
    if not installer.exists():
        raise SystemExit(f"Inno Setup finished but {installer} is missing.")
    return installer


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--skip-app", action="store_true", help="reuse the existing CashoutStudio/ build")
    parser.add_argument("--edition", choices=(*EDITIONS, "all"), default="all")
    parser.add_argument(
        "--manifest-only",
        action="store_true",
        help="stage the payloads and write the size report without compiling",
    )
    parser.add_argument(
        "--sign-command",
        default=os.environ.get("CASHOUT_SIGN_COMMAND", ""),
        help="Optional Authenticode command template using {file} (or set CASHOUT_SIGN_COMMAND)",
    )
    args = parser.parse_args()

    if not args.skip_app:
        subprocess.run([sys.executable, str(ROOT / "build_dist.py")], check=True)

    chosen = list(EDITIONS) if args.edition == "all" else [args.edition]
    report: dict[str, dict] = {}
    checksums: list[str] = []
    for edition in chosen:
        print(f"\n########## {edition.upper()} ##########")
        payload = stage_edition(edition, sign_command=args.sign_command)
        entry = {
            "edition": edition,
            "payload_bytes": directory_size(payload),
            "components": sorted(FEATURES[edition]),
        }
        if not args.manifest_only:
            installer = compile_installer(payload, edition)
            if args.sign_command:
                sign_binary(installer, args.sign_command)
            digest = sha256_file(installer)
            checksums.append(f"{digest}  {installer.name}")
            entry["installer_bytes"] = installer.stat().st_size
            entry["installer"] = str(installer)
            entry["sha256"] = digest
        report[edition] = entry
        print(f"[{edition}] payload {entry['payload_bytes'] / 1e6:.1f} MB"
              + (f", installer {entry['installer_bytes'] / 1e6:.1f} MB" if "installer_bytes" in entry else ""))

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    if checksums:
        (OUTPUT_DIR / "SHA256SUMS.txt").write_text("\n".join(checksums) + "\n", encoding="utf-8")
    report_path = OUTPUT_DIR / "edition_sizes.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"\nSize report: {report_path}")
    if args.manifest_only:
        print("Manifests only: no installer was compiled.")


if __name__ == "__main__":
    main()
