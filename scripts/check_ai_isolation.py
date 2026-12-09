#!/usr/bin/env python3
"""Proves the protected AI sources and configuration are byte-for-byte intact.

    python scripts/check_ai_isolation.py           # verify
    python scripts/check_ai_isolation.py --write   # (re)record the manifest

The manifest (installer/protected_ai_files.sha256) is a plain list of
"sha256  relative/path" lines, recorded from the untouched tree. Verification
fails if any listed file is missing or changed. Adding a file to a protected
area is caught too: the directories below are scanned for files the manifest
does not list.

This is deliberately independent of git, so it keeps working in a source
archive and cannot be satisfied by committing a change.
"""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "installer" / "protected_ai_files.sha256"

# Files and directories that implement or configure AI. They may be read and
# packaged, never edited.
PROTECTED_FILES = [
    "backend/app/config.py",
    "backend/app/audiocpp.py",
    "backend/app/audio_buffers.py",
    "backend/app/stems.py",
    "backend/app/midi.py",
    "backend/app/voices.py",
    "backend/app/separation.py",
    "backend/app/spotify.py",
    "backend/app/init_progress.py",
    "backend/app/api/routes_orchestrator.py",
    "backend/app/api/routes_proxy.py",
    "backend/app/api/routes_yue2_upload.py",
    "backend/app/api/routes_voices.py",
    "backend/app/api/routes_midi.py",
    "backend/app/api/routes_stems.py",
    "backend/app/api/routes_separation.py",
    "backend/app/api/routes_treblo.py",
    "backend/app/api/routes_spotify.py",
    "backend/app/api/routes_lora_dataset.py",
    "backend/app/api/routes_coproducer.py",
    "backend/requirements.txt",
    "frontend/src/stores/aceStep.ts",
    "frontend/src/stores/yue2.ts",
    "frontend/src/stores/loraTraining.ts",
    "frontend/src/stores/orchestrator.ts",
    "frontend/src/api/aceStep.ts",
    "frontend/src/api/aceStepTraining.ts",
    "frontend/src/api/yue2.ts",
    "frontend/src/api/stableAudio.ts",
    "frontend/src/api/voices.ts",
    "frontend/src/api/separation.ts",
    "frontend/src/api/spotify.ts",
    "frontend/src/api/loraDataset.ts",
    "frontend/src/components/editor/GenerativeFill.vue",
    "frontend/src/components/editor/CoProducerPanel.vue",
    "frontend/src/components/editor/MasteringPanel.vue",
    "frontend/src/components/editor/EffectDesigner.vue",
    "frontend/src/components/editor/CollabPanel.vue",
    "frontend/src/audio/generativeFill.ts",
    "frontend/src/audio/customEffects.ts",
    "setup_models.bat",
    "setup_models.ps1",
]

PROTECTED_DIRS = [
    "backend/app/orchestrator",
    "frontend/src/views/ace-step",
    "frontend/src/views/stable-audio",
    "frontend/src/views/voices",
    "frontend/src/views/separation",
    "frontend/src/views/treblo",
    "frontend/src/views/yue2",
    "frontend/src/components/lora",
    "external/patches",
]


def protected_paths() -> list[Path]:
    paths: set[Path] = set()
    for name in PROTECTED_FILES:
        path = ROOT / name
        if path.exists():
            paths.add(path)
    for name in PROTECTED_DIRS:
        directory = ROOT / name
        if directory.exists():
            paths.update(
                p for p in directory.rglob("*")
                # Compiled bytecode is a build artifact, not source: it changes
                # whenever the module is imported and says nothing about
                # whether the AI implementation was edited.
                if p.is_file() and p.suffix != ".pyc" and "__pycache__" not in p.parts
            )
    return sorted(paths, key=lambda p: p.relative_to(ROOT).as_posix())


def digest(path: Path) -> str:
    sha = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            sha.update(block)
    return sha.hexdigest()


def write_manifest() -> None:
    lines = [f"{digest(path)}  {path.relative_to(ROOT).as_posix()}" for path in protected_paths()]
    MANIFEST.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"recorded {len(lines)} protected files in {MANIFEST.relative_to(ROOT)}")


def verify() -> int:
    if not MANIFEST.exists():
        print("no manifest - run with --write once, on an untouched tree")
        return 1
    recorded = {}
    for line in MANIFEST.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        sha, name = line.split("  ", 1)
        recorded[name] = sha

    problems: list[str] = []
    for name, sha in recorded.items():
        path = ROOT / name
        if not path.exists():
            problems.append(f"missing: {name}")
        elif digest(path) != sha:
            problems.append(f"modified: {name}")
    for path in protected_paths():
        name = path.relative_to(ROOT).as_posix()
        if name not in recorded:
            problems.append(f"new protected file: {name}")

    if problems:
        print(f"{len(problems)} protected AI file(s) changed:")
        for problem in problems:
            print(f"  {problem}")
        return 1
    print(f"protected AI sources and configuration unchanged ({len(recorded)} files verified)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="record the current tree as the baseline")
    args = parser.parse_args()
    if args.write:
        write_manifest()
        return 0
    return verify()


if __name__ == "__main__":
    raise SystemExit(main())
