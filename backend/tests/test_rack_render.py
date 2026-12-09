"""Tests for the native rack render command sequence.

Run with the backend interpreter:

    python -m unittest discover -s backend/tests -v
"""
from __future__ import annotations

import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "backend"))

from app import rack_render  # noqa: E402


def tiny_wav(path: Path) -> None:
    frames = 480
    data = b"".join(struct.pack("<ff", 0.1, 0.1) for _ in range(frames))
    header = (
        b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
        + b"fmt " + struct.pack("<IHHIIHH", 16, 3, 2, 48000, 48000 * 8, 8, 32)
        + b"data" + struct.pack("<I", len(data))
    )
    path.write_bytes(header + data)


def rack_document(sample_url: str) -> dict:
    return {
        "channels": [
            {
                "id": "c1",
                "name": "Kick",
                "sourceUrl": sample_url,
                "steps": [True, False, True, False],
                "settings": {"volume": 0.8, "pan": -0.2, "muted": False, "solo": False},
                "enabled": True,
            },
            {
                "id": "c2",
                "name": "No sample",
                "sourceUrl": "/api/tracks/999/audio",
                "steps": [True],
                "settings": {},
            },
        ],
        "stepsPerBar": 4,
        "bars": 1,
        "swing": 0.0,
    }


class RackRenderTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.sample = self.dir / "kick.wav"
        tiny_wav(self.sample)
        self.calls: list[dict] = []

        def fake_call(**command):
            self.calls.append(command)
            if command.get("cmd") == "renderRack":
                tiny_wav(Path(command["path"]))
            return {"ok": True}

        self.patchers = [
            mock.patch.object(rack_render.native_engine.engine, "call", side_effect=fake_call),
            mock.patch.object(rack_render.db, "get_track", lambda track_id: {"audio_path": str(self.sample)} if track_id == 1 else None),
            mock.patch.object(rack_render.db, "model_dir", lambda model: self.dir),
            mock.patch.object(rack_render.db, "insert_track", lambda **kwargs: 7),
        ]
        for patcher in self.patchers:
            patcher.start()

    def tearDown(self) -> None:
        for patcher in reversed(self.patchers):
            patcher.stop()
        self.tmp.cleanup()

    def test_command_sequence(self) -> None:
        result = rack_render.render_rack(rack_document("/api/tracks/1/audio"), 120, 1, "Test")
        kinds = [call["cmd"] for call in self.calls]
        self.assertIn("load", kinds)
        self.assertIn("rackChannel", kinds)
        self.assertIn("patternConfig", kinds)
        self.assertIn("patternNote", kinds)
        self.assertIn("renderRack", kinds)
        # The transport is turned on for the render and off afterwards.
        self.assertEqual(kinds[kinds.index("rackPlay")], "rackPlay")
        self.assertEqual(self.calls[-1], {"cmd": "rackPlay", "play": False})
        self.assertEqual(result["id"], 7)
        self.assertEqual(result["audio_url"], "/api/tracks/7/audio")
        self.assertEqual(result["channels"], 1)  # the missing sample is not claimed
        self.assertEqual(result["notes"], 2)     # two lit steps
        self.assertEqual(result["missingSamples"], ["No sample"])

    def test_note_channel_uses_notes(self) -> None:
        rack = rack_document("/api/tracks/1/audio")
        rack["channels"][0] = {
            "id": "c1", "name": "Lead", "sourceUrl": "/api/tracks/1/audio",
            "steps": [False] * 4, "settings": {},
            "notes": [
                {"id": "n1", "start": 0.5, "key": 64, "velocity": 0.5, "length": 2},
                {"id": "n2", "start": 1.0, "key": 67, "velocity": 1.0, "length": 1, "muted": True},
            ],
            "mode": "notes",
        }
        result = rack_render.render_rack(rack, 120, 1, "Test")
        notes = [call for call in self.calls if call.get("cmd") == "patternNote"]
        self.assertEqual(len(notes), 1)  # the muted note is skipped
        self.assertEqual(notes[0]["key"], 64)
        self.assertAlmostEqual(notes[0]["velocity"], 0.5)
        self.assertEqual(result["notes"], 1)

    def test_empty_rack_is_refused(self) -> None:
        with self.assertRaises(ValueError):
            rack_render.render_rack({"channels": []}, 120)

    def test_synth_channel_needs_no_sample(self) -> None:
        rack = {
            "channels": [{
                "id": "s1", "name": "Lead", "sourceUrl": "",
                "steps": [False] * 4, "settings": {},
                "instrument": {"kind": "synth", "waveform": 2, "cutoff": 2500},
                "notes": [{"id": "n1", "start": 0, "key": 60, "velocity": 1, "length": 1}],
                "mode": "notes",
            }],
            "stepsPerBar": 4, "bars": 1,
        }
        result = rack_render.render_rack(rack, 120, 1, "Synth")
        kinds = [call["cmd"] for call in self.calls]
        self.assertIn("rackSynth", kinds)
        self.assertNotIn("load", kinds)
        params = {call["param"] for call in self.calls if call["cmd"] == "instrumentParam"}
        self.assertEqual(params, {0, 7})  # waveform, cutoff
        self.assertEqual(result["channels"], 1)

    def test_lane_effects_are_rebuilt_and_reported(self) -> None:
        lanes = [{
            "id": "l1",
            "liveInserts": [
                {"id": "e1", "kind": "filter", "values": {"freq": 800, "q": 2, "type": 1}},
                {"id": "e2", "kind": "gain", "values": {"gain": 0.5}},
            ],
        }]
        result = rack_render.render_rack(rack_document("/api/tracks/1/audio"), 120, 1, "Test", lanes)
        native = [call for call in self.calls if call["cmd"] == "insertNative"]
        self.assertEqual(len(native), 1)
        self.assertEqual(native[0]["kind"], "filter")
        params = {(call["param"], call["value"]) for call in self.calls if call["cmd"] == "insertParam"}
        self.assertEqual(params, {(0, 800.0), (1, 2.0), (2, 1.0)})
        self.assertEqual(result["effects"], 1)
        self.assertEqual(result["unsupportedEffects"], ["gain"])

    def test_sidechain_assignments_are_mapped_and_validated(self) -> None:
        lanes = [
            {"id": "l0", "sidechains": {}},
            {"id": "l1", "sidechains": {"0": 0, "1": 3}},
        ]
        result = rack_render.render_rack(rack_document("/api/tracks/1/audio"), 120, 1, "Test", lanes)
        calls = [call for call in self.calls if call["cmd"] == "sidechain"]
        self.assertEqual(calls, [{"cmd": "sidechain", "track": 1, "slot": 0, "source": 0}])
        self.assertEqual(result["sidechains"], 1)
        # A key that is not an earlier track is reported, never sent.
        self.assertEqual(result["rejectedSidechains"], [{"lane": 1, "slot": 1, "source": 3}])

    def test_automation_clips_are_mapped_to_parameter_targets(self) -> None:
        automation = [
            {
                "id": "a1", "target": "instrument:0:cutoff", "startSec": 0, "lengthSec": 2,
                "loop": False, "enabled": True,
                "points": [
                    {"position": 0, "value": 200, "curve": "linear"},
                    {"position": 1, "value": 3000, "curve": "smooth"},
                ],
            },
            {
                "id": "a2", "target": "mixer:1:volume", "startSec": 1, "lengthSec": 4,
                "loop": True, "enabled": True,
                "points": [{"position": 0, "value": 0.5, "curve": "step"}],
            },
            {"id": "a3", "target": "bogus:1", "startSec": 0, "lengthSec": 1, "points": []},
        ]
        result = rack_render.render_rack(
            rack_document("/api/tracks/1/audio"), 120, 1, "Test", [], automation
        )
        lanes = [call for call in self.calls if call["cmd"] == "autoLane"]
        self.assertEqual(len(lanes), 2)
        self.assertEqual((lanes[0]["kind"], lanes[0]["param"]), (0, 7))  # instrument cutoff
        self.assertEqual(lanes[0]["loop"], False)
        self.assertEqual(lanes[1]["kind"], 2)  # mixer volume
        points = [call for call in self.calls if call["cmd"] == "autoPoint"]
        self.assertEqual([p["curve"] for p in points], [1, 2, 0])
        self.assertEqual(result["automationClips"], 2)
        self.assertEqual(result["unsupportedAutomationTargets"], ["bogus:1"])


if __name__ == "__main__":
    unittest.main()
