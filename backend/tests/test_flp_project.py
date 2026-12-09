"""Tests for the FLP -> Cashout project mapping.

Run with the backend's interpreter (stdlib unittest, no extra dependency):

    python -m unittest discover -s backend/tests -v
"""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "backend"))

from app import flp_project  # noqa: E402


def neutral_document(sample_path: str) -> dict:
    return {
        "format": "cashout-flp-1",
        "version": "26.1.7.5654",
        "tempo": 128.0,
        "ppq": 96,
        "swing": 0,
        "channels": [
            {"index": 0, "name": "Kick", "type": 0, "samplePath": sample_path, "volume": 10000, "pan": 6400, "color": 0},
            {"index": 1, "name": "Synth", "type": 1, "samplePath": "", "volume": 10000, "pan": 6400, "color": 0},
        ],
        "patterns": [
            {
                "index": 1,
                "name": "Beat",
                "color": None,
                "notes": [
                    {"position": 0, "length": 48, "channel": 0, "key": 60, "velocity": 100, "pan": 64, "finePitch": 120, "muted": False},
                    {"position": 48, "length": 48, "channel": 0, "key": 62, "velocity": 64, "pan": 64, "finePitch": 120, "muted": False},
                    {"position": 96, "length": 48, "channel": 1, "key": 64, "velocity": 100, "pan": 64, "finePitch": 120, "muted": False},
                ],
            },
            {"index": 2, "name": "Empty", "color": None, "notes": []},
        ],
        "arrangements": [
            {
                "index": 0,
                "name": "Arrangement",
                "tracks": [
                    {"index": 0, "name": "Drums", "enabled": True, "color": 0, "mixerTrack": 1},
                    *[
                        {"index": i, "name": "", "enabled": True, "color": 0, "mixerTrack": 0}
                        for i in range(1, 500)
                    ],
                ],
                "items": [
                    {"position": 0, "length": 384, "track": 0, "kind": "pattern", "index": 1, "muted": False},
                    {
                        "position": 0, "length": 96, "track": 0, "kind": "channel", "index": 0,
                        "muted": False, "gain": 1.0, "fadeInMs": 0, "fadeOutMs": 0,
                    },
                ],
                "markers": [],
            }
        ],
        "mixer": [{"index": 0, "name": "Master", "enabled": True, "solo": False, "color": 0, "latencyMs": None, "routes": []}],
        "mixerControls": [
            {"track": 1, "param": 0x1FC0, "value": 10000},
            {"track": 1, "param": 0x1FC1, "value": 3200},
        ],
        "warnings": [],
    }


class MappingTests(unittest.TestCase):
    def test_project_shape(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            sample = Path(tmp) / "kick.wav"
            sample.write_bytes(b"RIFF")
            with mock.patch.object(flp_project.db, "model_dir", lambda model: Path(tmp)), \
                 mock.patch.object(flp_project.db, "insert_track", lambda **kwargs: 42):
                project, report = flp_project.build_project(neutral_document(str(sample)))

        self.assertEqual(project["version"], 2)
        self.assertEqual(project["bpm"], 128)
        self.assertEqual(len(project["lanes"]), 1)  # the 499 empty FL tracks are not lanes
        self.assertEqual(project["lanes"][0]["name"], "Drums")
        self.assertEqual(project["rack"]["channels"][0]["sourceUrl"], "/api/tracks/42/audio")
        self.assertEqual(report["channelsImported"], 1)
        self.assertEqual(report["channelsSkipped"][0]["name"], "Synth")
        self.assertEqual(report["patternsImported"], 2)
        self.assertEqual(report["notesImported"], 2)  # the synth channel has no sample
        self.assertEqual(report["patternClipsNotImported"], 1)
        self.assertEqual(report["audioClipsImported"], 1)

    def test_active_pattern_is_loaded_into_channels(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            sample = Path(tmp) / "kick.wav"
            sample.write_bytes(b"RIFF")
            with mock.patch.object(flp_project.db, "model_dir", lambda model: Path(tmp)), \
                 mock.patch.object(flp_project.db, "insert_track", lambda **kwargs: 42):
                project, _ = flp_project.build_project(neutral_document(str(sample)))
        channel = project["rack"]["channels"][0]
        self.assertEqual(len(channel["notes"]), 2)
        self.assertEqual(channel["notes"][0]["key"], 60)
        self.assertAlmostEqual(channel["notes"][1]["velocity"], 0.5, places=3)

    def test_missing_sample_is_reported_not_invented(self) -> None:
        document = neutral_document(r"C:\does\not\exist\kick.wav")
        project, report = flp_project.build_project(document)
        self.assertEqual(project["rack"]["channels"], [])
        self.assertIn(r"C:\does\not\exist\kick.wav", report["missingSamples"])

    def test_mixer_controls_map_to_lane_settings(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            sample = Path(tmp) / "kick.wav"
            sample.write_bytes(b"RIFF")
            with mock.patch.object(flp_project.db, "model_dir", lambda model: Path(tmp)), \
                 mock.patch.object(flp_project.db, "insert_track", lambda **kwargs: 42):
                project, _ = flp_project.build_project(neutral_document(str(sample)))
        settings = project["lanes"][0]["settings"]
        self.assertGreater(settings["volume"], 0)
        self.assertLess(settings["pan"], 0)  # 3200 is left of FL's 6400 centre

    def test_garbage_does_not_raise(self) -> None:
        project, report = flp_project.build_project({})
        self.assertEqual(project["version"], 2)
        self.assertEqual(report["patternsImported"], 0)
        self.assertTrue(project["rack"]["patterns"])


if __name__ == "__main__":
    unittest.main()
