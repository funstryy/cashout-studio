"""Project-independent preset store.

Presets belong to the user, not to a project: a synth patch saved while
working on one song has to be there for the next one. They live in one JSON
file per profile under the app's data folder, written atomically so an
interrupted save cannot truncate the list.

Deliberately simple and dependency-free: a preset is a name, a kind and an
opaque state object that the caller (the instrument or effect model) owns.
This module never interprets the state, so adding an instrument parameter
does not require touching the store.
"""
from __future__ import annotations

import json
import os
import time
import uuid
from pathlib import Path
from typing import Any, Optional

from .db import DATA_DIR

PRESET_DIR = DATA_DIR / "presets"
KINDS = ("instrument", "effect")


def _path(user_id: int) -> Path:
    return PRESET_DIR / f"user{user_id}.json"


def _read(user_id: int) -> list[dict]:
    path = _path(user_id)
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return []
    return data if isinstance(data, list) else []


def _write(user_id: int, presets: list[dict]) -> None:
    PRESET_DIR.mkdir(parents=True, exist_ok=True)
    path = _path(user_id)
    temporary = path.with_suffix(".json.tmp")
    temporary.write_text(json.dumps(presets, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    os.replace(temporary, path)


def list_presets(user_id: int, kind: Optional[str] = None) -> list[dict]:
    presets = _read(user_id)
    if kind is not None:
        presets = [preset for preset in presets if preset.get("kind") == kind]
    return presets


def save_preset(user_id: int, name: str, kind: str, state: Any) -> dict:
    if kind not in KINDS:
        raise ValueError(f"unknown preset kind {kind!r}")
    clean = name.strip() or "Preset"
    presets = _read(user_id)
    preset = {
        "id": uuid.uuid4().hex,
        "name": clean,
        "kind": kind,
        "state": state,
        "createdAt": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
    }
    presets.append(preset)
    _write(user_id, presets)
    return preset


def rename_preset(user_id: int, preset_id: str, name: str) -> Optional[dict]:
    presets = _read(user_id)
    for preset in presets:
        if preset.get("id") == preset_id:
            preset["name"] = name.strip() or preset.get("name") or "Preset"
            _write(user_id, presets)
            return preset
    return None


def delete_preset(user_id: int, preset_id: str) -> bool:
    presets = _read(user_id)
    remaining = [preset for preset in presets if preset.get("id") != preset_id]
    if len(remaining) == len(presets):
        return False
    _write(user_id, remaining)
    return True
