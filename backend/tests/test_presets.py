"""Tests for the project-independent preset store."""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "backend"))

from app import presets  # noqa: E402


class PresetStoreTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.patcher = mock.patch.object(presets, "PRESET_DIR", self.root)
        self.patcher.start()

    def tearDown(self) -> None:
        self.patcher.stop()
        self.tmp.cleanup()

    def test_save_list_and_roundtrip(self) -> None:
        saved = presets.save_preset(2, "Bright Lead", "instrument", {"kind": "synth", "cutoff": 3200})
        listed = presets.list_presets(2)
        self.assertEqual(len(listed), 1)
        self.assertEqual(listed[0]["id"], saved["id"])
        self.assertEqual(listed[0]["state"], {"kind": "synth", "cutoff": 3200})
        # Another profile has its own list.
        self.assertEqual(presets.list_presets(3), [])

    def test_kind_filter(self) -> None:
        presets.save_preset(1, "Synth", "instrument", {})
        presets.save_preset(1, "Delay", "effect", {})
        self.assertEqual(len(presets.list_presets(1, "instrument")), 1)
        self.assertEqual(len(presets.list_presets(1, "effect")), 1)
        self.assertEqual(len(presets.list_presets(1)), 2)

    def test_rename_and_delete(self) -> None:
        saved = presets.save_preset(1, "Old", "instrument", {})
        renamed = presets.rename_preset(1, saved["id"], "New")
        self.assertEqual(renamed["name"], "New")
        self.assertEqual(presets.list_presets(1)[0]["name"], "New")
        self.assertTrue(presets.delete_preset(1, saved["id"]))
        self.assertFalse(presets.delete_preset(1, saved["id"]))
        self.assertEqual(presets.list_presets(1), [])

    def test_unknown_kind_is_refused(self) -> None:
        with self.assertRaises(ValueError):
            presets.save_preset(1, "x", "video", {})

    def test_corrupt_store_reads_as_empty(self) -> None:
        presets.PRESET_DIR.mkdir(parents=True, exist_ok=True)
        (presets.PRESET_DIR / "user1.json").write_text("{not json", encoding="utf-8")
        self.assertEqual(presets.list_presets(1), [])
        # And it recovers on the next save.
        presets.save_preset(1, "Ok", "instrument", {})
        self.assertEqual(len(presets.list_presets(1)), 1)


if __name__ == "__main__":
    unittest.main()
