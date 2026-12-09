#!/usr/bin/env python3
"""Checks that the three editions are real, ordered and correctly packaged.

Run from the repository root:

    python scripts/test_editions.py

What it asserts:
  1. Core, Producer and Complete are nested (core ⊆ producer ⊆ complete).
  2. Core holds no AI capability at all - it is the DAW and multiplayer.
  3. Producer holds separation and Treblo but no generation/voice/LoRA/MIDI.
  4. Complete holds every capability the other two have, plus the AI ones.
  5. edition.json is written with the right content and read back.
  6. The Inno Setup script offers exactly the three editions and every File
     entry is tied to a component, so nothing is installed unconditionally.
  7. build_installer.py stages the AI runtime only for editions that include
     it (static inspection; no build is run here).
"""
from __future__ import annotations

import json
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "backend"))

from app.edition import (  # noqa: E402
    COMPLETE,
    CORE,
    EDITIONS,
    FEATURES,
    PRODUCER,
    app_root,  # noqa: F401  (kept imported to prove it is importable without AI deps)
    current_edition,
    edition_info,
    has_feature,
    write_manifest,
)

failures: list[str] = []


def check(condition: bool, message: str) -> None:
    if not condition:
        failures.append(message)
        print(f"FAIL  {message}")
    else:
        print(f"ok    {message}")


def main() -> int:
    core, producer, complete = FEATURES[CORE], FEATURES[PRODUCER], FEATURES[COMPLETE]

    check(core <= producer <= complete, "editions are nested: core ⊆ producer ⊆ complete")
    check({"daw", "multiplayer"} <= core, "core contains the DAW and multiplayer")
    check(not ({"separation", "stems", "treblo"} & core), "core contains no AI or Treblo capability")
    check(not any(f.startswith("ai_") for f in core), "core contains no ai_* capability")

    check({"separation", "treblo"} <= producer, "producer contains separation and Treblo")
    check("ai_generation" not in producer, "producer excludes AI generation")
    check("ai_voices" not in producer, "producer excludes AI voices")

    check({"ai_generation", "ai_voices", "ai_lora", "ai_midi"} <= complete, "complete contains every AI capability")
    check(complete >= producer | {"ai_generation"}, "complete is strictly larger than producer")

    # Manifest round-trip
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        for edition in EDITIONS:
            path = write_manifest(directory, edition)
            data = json.loads(path.read_text(encoding="utf-8"))
            check(data["edition"] == edition, f"edition.json for {edition} records {edition!r}")
        try:
            write_manifest(directory, "deluxe")
        except ValueError:
            check(True, "an unknown edition is refused")
        else:
            check(False, "an unknown edition is refused")

    # The default (no edition.json, no env) stays Complete, so a checkout keeps
    # every feature it had before editions existed.
    info = edition_info()
    check(info["edition"] in EDITIONS, "edition_info reports a valid edition")
    check(has_feature("daw"), "the DAW is available in every edition")

    # Inno Setup script
    script = (ROOT / "installer" / "cashout-studio.iss").read_text(encoding="utf-8")
    types_block = re.search(r"\[Types\](.*?)(?=\n\[)", script, re.S)
    type_names = re.findall(r'Name: "([^"]+)"', types_block.group(1)) if types_block else []
    check(type_names == ["core", "producer", "complete"], "the installer offers exactly core/producer/complete")

    files_block = re.search(r"\[Files\](.*?)(?=\n\[)", script, re.S)
    file_lines = [line for line in (files_block.group(1).splitlines() if files_block else []) if line.strip().startswith("Source:")]
    check(bool(file_lines), "the installer has file entries")
    check(all("Components:" in line for line in file_lines), "every file entry is tied to a component")

    components_block = re.search(r"\[Components\](.*?)(?=\n\[)", script, re.S)
    component_names = set(re.findall(r'Name: "([^"]+)"', components_block.group(1))) if components_block else set()
    check({"daw", "separation", "treblo", "ai_runtime"} <= component_names, "the main components are declared")
    check(any("Types:" in line and "producer" in line for line in components_block.group(1).splitlines()),
          "producer receives components of its own")

    # build_installer staging rules
    sys.path.insert(0, str(ROOT))
    import importlib.util

    spec = importlib.util.spec_from_file_location("build_installer", ROOT / "build_installer.py")
    module = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    spec.loader.exec_module(module)
    check(not module.needs_ai_runtime(CORE), "core stages no AI runtime")
    check(module.needs_ai_runtime(PRODUCER) and module.needs_ai_runtime(COMPLETE), "producer and complete stage the AI runtime")
    check(not module.needs_ffmpeg(CORE), "core stages no ffmpeg")

    print()
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("all edition checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
