#!/usr/bin/env python3
"""VST3 MIDI acceptance test for Cashout's engine.

Loads the same-toolchain mini test plugin (engine/tests/mini_plugin.cpp),
injects note on / CC / note off through the engine's deterministic MIDI
source, renders a block, and reads the log the plugin itself wrote. It passes
when the plugin received the notes as VST3 events and the mod wheel as a
mapped parameter change.

    python scripts/test_vst3_midi.py
    python scripts/test_vst3_midi.py --plugin engine/build-vst3/VST3/cashout_mini_test.vst3

Requires a VST3-enabled engine build and the mini test plugin
(-DCASHOUT_BUILD_VST3_TEST_PLUGIN=ON). Nothing is downloaded or installed.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import re
import socket
import struct
import subprocess
import tempfile
import time
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_ENGINE = ROOT / "engine" / "build-vst3" / "cashout_engine.exe"
DEFAULT_PLUGIN = ROOT / "engine" / "build-vst3" / "VST3" / "cashout_mini_test.vst3"


class Engine:
    def __init__(self, executable: Path, port: int, env: dict) -> None:
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        self.process = subprocess.Popen(
            [str(executable), "--port", str(port)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            env=env,
            creationflags=flags,
        )
        deadline = time.time() + 30
        while time.time() < deadline:
            try:
                self.socket = socket.create_connection(("127.0.0.1", port), timeout=2)
                break
            except OSError:
                time.sleep(0.2)
        else:
            raise SystemExit("the engine did not start listening")
        self.stream = self.socket.makefile("rwb")
        self.socket.settimeout(180)

    def call(self, **command) -> dict:
        self.stream.write((json.dumps(command) + "\n").encode())
        self.stream.flush()
        line = self.stream.readline()
        if not line:
            raise SystemExit("the engine closed the connection")
        return json.loads(line)

    def close(self) -> None:
        try:
            self.socket.close()
        except OSError:
            pass
        self.process.terminate()
        try:
            self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()


def write_tone(path: Path, seconds: float = 0.3, rate: int = 44100) -> None:
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(rate)
        out.writeframes(
            b"".join(
                struct.pack("<h", int(12000 * math.sin(2 * math.pi * 220 * i / rate)))
                for i in range(int(seconds * rate))
            )
        )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", default=str(DEFAULT_ENGINE))
    parser.add_argument("--plugin", default=str(DEFAULT_PLUGIN))
    parser.add_argument("--port", type=int, default=9331)
    args = parser.parse_args()

    engine_path = Path(args.engine)
    plugin_path = Path(args.plugin)
    if not engine_path.is_file():
        raise SystemExit(f"engine not found: {engine_path} (build with -DCASHOUT_ENGINE_VST3=ON)")
    if not plugin_path.exists():
        raise SystemExit(f"plugin not found: {plugin_path} (configure with -DCASHOUT_BUILD_VST3_TEST_PLUGIN=ON)")

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        tone = work / "tone.wav"
        rendered = work / "render.wav"
        log = work / "plugin.log"
        write_tone(tone)

        env = dict(os.environ)
        env["CASHOUT_MINI_LOG"] = str(log)
        restored: dict = {}
        gain = None
        expression_type = None
        engine = Engine(engine_path, args.port, env)
        try:
            engine.call(cmd="load", id="tone", path=str(tone))
            engine.call(cmd="addClip", track=0, buffer="tone", start=0,
                        trimStart=0, trimEnd=0.3, gain=1.0)
            engine.call(cmd="play")
            engine.call(cmd="track", index=0, armed=True)
            loaded = engine.call(cmd="insert", track=0, slot=0, path=str(plugin_path))
            print("plugin:", loaded)
            if not loaded.get("ok"):
                return 1

            # Sample-accurate automation first, at transport time 0: a point
            # 4 ms into a 1 s clip must reach the plugin at frame 192 of the
            # first 512-frame block, not at its start.
            engine.call(cmd="autoLane", id=5, kind=1, track=0, slot=0, param=0,
                        start=0, length=1, loop=False, enabled=True)
            engine.call(cmd="autoPoint", id=5, position=0, value=0.2, curve=1)
            engine.call(cmd="autoPoint", id=5, position=0.004, value=0.8, curve=1)
            engine.call(cmd="renderRack", path=str(rendered), seconds=0.1, bpm=120)
            # Two changes at the same sample collapse to the last one (VST3
            # semantics), so the lane has to stop before the mod wheel can be
            # observed on its own.
            engine.call(cmd="autoEnable", id=5, enabled=False)

            # Apply the arming command on the audio thread before injecting:
            # the MIDI drain runs before the block's command drain.
            engine.call(cmd="track", index=0, armed=True)
            engine.call(cmd="renderRack", path=str(rendered), seconds=0.05, bpm=120)

            # Per-note expression: enumerate the plugin's types, hold a note
            # so there is something to address, then send a value for it.
            expressions = engine.call(cmd="insertExpressions", track=0, slot=0)
            print("expressions:", expressions)
            expression_type = (expressions.get("expressions") or [{}])[0].get("typeId")
            engine.call(cmd="midiInject", status=0x90, data1=62, data2=100)
            engine.call(cmd="renderRack", path=str(rendered), seconds=0.05, bpm=120)
            engine.call(cmd="insertExpression", track=0, slot=0, key=62,
                        typeId=expression_type, value=0.35, offset=0)
            engine.call(cmd="renderRack", path=str(rendered), seconds=0.05, bpm=120)
            engine.call(cmd="midiInject", status=0x80, data1=62, data2=0)
            engine.call(cmd="renderRack", path=str(rendered), seconds=0.05, bpm=120)

            engine.call(cmd="midiInject", status=0x90, data1=60, data2=100)  # note on
            engine.call(cmd="midiInject", status=0xB0, data1=1, data2=64)    # mod wheel
            engine.call(cmd="midiInject", status=0x90, data1=60, data2=80)   # same key again
            engine.call(cmd="midiInject", status=0x80, data1=60, data2=0)    # note off
            engine.call(cmd="midiInject", status=0x80, data1=60, data2=0)    # note off

            reply = engine.call(cmd="renderRack", path=str(rendered), seconds=0.2, bpm=120)
            print("render:", reply)
            if not reply.get("ok"):
                return 1

            # Pattern notes from a rack channel reach the VST insert of the
            # channel's mixer track, at the note's own sample. One step is
            # 6000 frames at 120 BPM / 16 steps, so step 1 starts at frame
            # 6000 = block 11 (512-frame blocks) + offset 368, and its one-step
            # gate releases at frame 6368 = block 12 + offset 224.
            engine.call(cmd="rackSynth", channel=0, mixerTrack=0)
            engine.call(cmd="patternNote", channel=0, step=1, key=64, velocity=1.0,
                        length=0, expression=0.6)
            engine.call(cmd="rackPlay", play=True)
            reply = engine.call(cmd="renderRack", path=str(rendered), seconds=0.3, bpm=120)
            print("pattern render:", reply)
            if not reply.get("ok"):
                return 1

            # Plugin state round-trip: save at one value, move away, restore.
            engine.call(cmd="insertParamId", track=0, slot=0, id=0, value=0.9)
            saved = engine.call(cmd="insertState", track=0, slot=0)
            engine.call(cmd="insertParamId", track=0, slot=0, id=0, value=0.1)
            restored = engine.call(cmd="insertSetState", track=0, slot=0, state=saved.get("state", ""))
            params = engine.call(cmd="insertParams", track=0, slot=0)
            gain = next((p["value"] for p in params.get("parameters") or [] if p["id"] == 0), None)
            raw_state = bytes.fromhex(saved.get("state", ""))
            print("state round-trip:", {"saved_bytes": len(raw_state),
                                        "raw": raw_state.hex(),
                                        "restore": restored, "gain": gain})
        finally:
            engine.close()

        received = log.read_text(encoding="utf-8") if log.exists() else ""
        print("plugin received:\n" + (received or "  (nothing)"))

        checks = [
            ("noteOn 60", "note on reached the plugin"),
            ("noteOff 60", "note off reached the plugin"),
            ("param 0 0.503937", "mod wheel reached the mapped parameter"),
            ("param 0 0.800000 @192", "automation point reached the plugin at its own sample"),
        ]
        failed = False
        for needle, what in checks:
            ok = needle in received
            print(("PASS: " if ok else "FAIL: ") + what)
            failed = failed or not ok

        # Pattern notes: step 1 is at frame 6000 (block 11 of 512 -> offset
        # 368) and the one-step gate releases at 6368 (block 12 -> offset
        # 224). The sequencer truncates a floating-point 367.999 to 367, so
        # the check allows one sample.
        state_ok = restored.get("ok") and gain is not None and abs(float(gain) - 0.9) < 0.01
        print(("PASS: " if state_ok else "FAIL: ") + "plugin state was saved and restored")
        failed = failed or not state_ok

        # The expression must reference the note it was sent for, by id.
        held_ids = [int(v) for v in re.findall(r"noteOn 62 [0-9.]+ 0 @\d+ id (\d+)", received)]
        expr_lines = re.findall(r"expr (\d+) (\d+) ([0-9.]+) @(\d+)", received)
        expr_ok = (
            bool(held_ids)
            and expression_type is not None
            and any(int(type_id) == expression_type
                    and int(note_id) in held_ids
                    and abs(float(value) - 0.35) < 0.01
                    for type_id, note_id, value, _ in expr_lines)
        )
        print(("PASS: " if expr_ok else "FAIL: ") + "note expression reached the plugin for its note")
        failed = failed or not expr_ok

        # Two overlapping notes of the same key must carry different ids, and
        # each note off must carry the id of the note it ends.
        ons = [int(value) for value in re.findall(r"noteOn 60 [0-9.]+ 0 @\d+ id (\d+)", received)]
        offs = [int(value) for value in re.findall(r"noteOff 60 0 @\d+ id (\d+)", received)]
        ids_ok = len(ons) >= 2 and len(set(ons)) == len(ons) and set(offs) == set(ons) and -1 not in ons
        print(("PASS: " if ids_ok else "FAIL: ") + "overlapping notes got distinct ids and matching releases")
        failed = failed or not ids_ok

        note_on = re.search(r"noteOn 64 1\.000000 0 @(\d+)", received)
        note_off = re.search(r"noteOff 64 0 @(\d+)", received)
        for match, expected, what in (
            (note_on, 368, "pattern note reached the insert at its own sample"),
            (note_off, 224, "pattern note was released after its gate"),
        ):
            ok = match is not None and abs(int(match.group(1)) - expected) <= 1
            print(("PASS: " if ok else "FAIL: ") + what)
            failed = failed or not ok

        # The pattern note's own expression, addressed to its note id.
        pattern_ids = [int(v) for v in re.findall(r"noteOn 64 1\.000000 0 @\d+ id (\d+)", received)]
        pattern_expr_ok = any(
            int(type_id) == expression_type and int(note_id) in pattern_ids
            and abs(float(value) - 0.6) < 0.01
            for type_id, note_id, value, _ in expr_lines
        )
        print(("PASS: " if pattern_expr_ok else "FAIL: ") + "pattern note expression reached its note")
        failed = failed or not pattern_expr_ok
        return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
