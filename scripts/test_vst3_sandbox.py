#!/usr/bin/env python3
"""Out-of-process VST3 sandbox isolation acceptance test.

Verifies that:
1. VST3 plugins run in a separate worker process (distinct PID).
2. Crashing the worker process does not crash or hang the audio engine.
3. A crashed insert outputs silence and reports dead status.
4. A new plugin can be loaded into the same slot afterwards and render audio.
"""
from __future__ import annotations

import argparse
import json
import math
import socket
import struct
import subprocess
import sys
import tempfile
import time
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_ENGINE = ROOT / "engine" / "build-vst3" / "cashout_engine.exe"
DEFAULT_PLUGIN = ROOT / "engine" / "build-vst3" / "VST3" / "cashout_mini_test.vst3"


class Engine:
    def __init__(self, executable: Path, port: int) -> None:
        flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        self.process = subprocess.Popen(
            [str(executable), "--port", str(port)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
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
        self.socket.settimeout(30)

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


def write_tone(path: Path, seconds: float = 0.25, rate: int = 44100) -> None:
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(rate)
        out.writeframes(
            b"".join(
                struct.pack("<h", int(16000 * math.sin(2 * math.pi * 220 * i / rate)))
                for i in range(int(seconds * rate))
            )
        )


def read_rms(path: Path) -> float:
    raw = path.read_bytes()
    index = raw.find(b"data")
    if index < 0:
        return 0.0
    payload = raw[index + 8 :]
    samples = struct.unpack(f"<{len(payload) // 4}f", payload)
    if not samples:
        return 0.0
    return math.sqrt(sum(x * x for x in samples) / len(samples))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", default=str(DEFAULT_ENGINE))
    parser.add_argument("--plugin", default=str(DEFAULT_PLUGIN))
    parser.add_argument("--port", type=int, default=9325)
    args = parser.parse_args()

    engine_path = Path(args.engine)
    plugin_path = Path(args.plugin)
    if not engine_path.is_file():
        raise SystemExit(f"engine not found: {engine_path}")
    if not plugin_path.exists():
        raise SystemExit(f"plugin not found: {plugin_path}")

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        tone = work / "tone.wav"
        rendered = work / "render.wav"
        write_tone(tone)

        engine = Engine(engine_path, args.port)
        try:
            assert engine.call(cmd="load", id="tone", path=str(tone))["ok"]
            assert engine.call(cmd="addClip", track=0, buffer="tone", start=0, trimStart=0, trimEnd=0.25, gain=1.0)["ok"]
            assert engine.call(cmd="play")["ok"]

            loaded = engine.call(cmd="insert", track=0, slot=0, path=str(plugin_path))
            print("loaded:", loaded)
            assert loaded["ok"]
            assert loaded["sandboxed"] is True
            assert loaded["alive"] is True
            worker_pid = int(loaded["workerPid"])
            assert worker_pid > 0 and worker_pid != engine.process.pid

            assert engine.call(cmd="seek", seconds=0)["ok"]
            assert engine.call(cmd="renderRack", path=str(rendered), seconds=0.25, bpm=120)["ok"]
            rms_alive = read_rms(rendered)
            print(f"rms before crash: {rms_alive:.5f}")
            assert rms_alive > 0.05

            crash_reply = engine.call(cmd="insertCrashTest", track=0, slot=0)
            print("after crash:", crash_reply)
            assert crash_reply["ok"]
            assert crash_reply["sandboxed"] is True
            assert crash_reply["alive"] is False
            assert "crashed" in crash_reply["crashError"].lower()

            probe = engine.call(cmd="insertProbe", track=0, slot=0)
            print("probe after crash:", probe)
            assert probe["ok"]
            assert probe["alive"] is False

            assert engine.call(cmd="seek", seconds=0)["ok"]
            assert engine.call(cmd="renderRack", path=str(rendered), seconds=0.25, bpm=120)["ok"]
            rms_dead = read_rms(rendered)
            print(f"rms after crash: {rms_dead:.5f}")
            assert rms_dead < 1e-6

            reloaded = engine.call(cmd="insert", track=0, slot=0, path=str(plugin_path))
            print("reloaded:", reloaded)
            assert reloaded["ok"]
            assert reloaded["sandboxed"] is True
            assert reloaded["alive"] is True
            assert int(reloaded["workerPid"]) != worker_pid

            assert engine.call(cmd="seek", seconds=0)["ok"]
            assert engine.call(cmd="renderRack", path=str(rendered), seconds=0.25, bpm=120)["ok"]
            rms_recovered = read_rms(rendered)
            print(f"rms after reload: {rms_recovered:.5f}")
            assert rms_recovered > 0.05

            true_balance = Path(r"C:\Program Files\Common Files\VST3\trueBalance.vst3")
            if true_balance.exists():
                tb = engine.call(cmd="insert", track=0, slot=1, path=str(true_balance))
                print("trueBalance (isolated):", tb)
                assert engine.call(cmd="status")["ok"]

            print("PASS: out-of-process VST3 sandbox survived worker crash and recovered")
            return 0
        finally:
            engine.close()


if __name__ == "__main__":
    sys.exit(main())
