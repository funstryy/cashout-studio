"""Which installation edition this copy is, and what it includes.

This module is deliberately small and dependency-free: it is read by the
backend at startup, by the installer build script and by the edition tests,
and it must never import any of the AI modules it merely describes.

The edition is chosen at install time (or with CASHOUT_EDITION for a source
checkout) and written to ``edition.json`` next to the application. The
default is ``complete`` so that an existing checkout keeps every feature it
had before editions existed - nothing silently disappears from a developer's
machine.

What an edition controls is *availability*, never implementation: the AI
systems themselves are untouched. Core simply has no AI runtime installed,
and the routers that would call one are not mounted.
"""
from __future__ import annotations

import json
import os
import sys
from pathlib import Path

CORE = "core"
PRODUCER = "producer"
COMPLETE = "complete"
EDITIONS = (CORE, PRODUCER, COMPLETE)

# Features are capabilities, not tabs. A route is mounted or not depending on
# whether its capability is in the edition.
FEATURES = {
    CORE: frozenset({"daw", "multiplayer"}),
    PRODUCER: frozenset({"daw", "multiplayer", "separation", "stems", "treblo"}),
    COMPLETE: frozenset({
        "daw",
        "multiplayer",
        "separation",
        "stems",
        "treblo",
        "ai_generation",
        "ai_voices",
        "ai_lora",
        "ai_midi",
        "ai_spotify",
    }),
}

LABELS = {
    CORE: "Cashout Studio Core",
    PRODUCER: "Cashout Studio Producer",
    COMPLETE: "Cashout Studio Complete",
}

DESCRIPTIONS = {
    CORE: "The complete DAW and built-in multiplayer, optimized for low-spec PCs. No AI runtime is installed.",
    PRODUCER: "The DAW, multiplayer, UVR 5 ensemble stem separation, and built-in Treblo (API key).",
    COMPLETE: "Everything: the DAW, multiplayer, all existing AI tools, UVR 5 ensemble stems, and Treblo.",
}


def app_root() -> Path:
    """The folder the running application lives in (checkout or frozen)."""
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parents[2]


def _read_installed() -> str | None:
    override = os.environ.get("CASHOUT_EDITION", "").strip().lower()
    if override in EDITIONS:
        return override
    manifest = app_root() / "edition.json"
    try:
        data = json.loads(manifest.read_text(encoding="utf-8"))
        edition = str(data.get("edition", "")).strip().lower()
        return edition if edition in EDITIONS else None
    except (OSError, ValueError):
        return None


def current_edition() -> str:
    return _read_installed() or COMPLETE


def has_feature(feature: str) -> bool:
    return feature in FEATURES[current_edition()]


def edition_info() -> dict:
    edition = current_edition()
    return {
        "edition": edition,
        "label": LABELS[edition],
        "description": DESCRIPTIONS[edition],
        "features": sorted(FEATURES[edition]),
        "all_editions": [
            {
                "edition": name,
                "label": LABELS[name],
                "description": DESCRIPTIONS[name],
                "features": sorted(FEATURES[name]),
            }
            for name in EDITIONS
        ],
    }


def write_manifest(directory: Path, edition: str) -> Path:
    """Writes edition.json for an install; used by the installer build."""
    if edition not in EDITIONS:
        raise ValueError(f"unknown edition {edition!r}")
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / "edition.json"
    path.write_text(
        json.dumps(
            {
                "edition": edition,
                "label": LABELS[edition],
                "features": sorted(FEATURES[edition]),
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    return path
