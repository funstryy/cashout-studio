#!/usr/bin/env python3
"""Real VST3 acceptance test for Cashout's engine.

Loads an actual installed VST3 plugin into the engine, enumerates the
parameters the plugin reports, sweeps them, renders audio at two values of
each and compares the result. It passes when at least one parameter
demonstrably changes the rendered audio - which is the only evidence that
parameter delivery reaches the plugin's DSP.

    python scripts/test_vst3_automation.py
    python scripts/test_vst3_automation.py --plugin "C:\\...\\X.vst3" --engine engine/build-vst3/cashout_engine.exe

Requires a VST3-enabled engine build and the plugin installed locally.
Nothing is downloaded or installed by this script.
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
DEFAULT_PLUGIN = Path(r"C:\Program Files\Common Files\VST3\purelimit.vst3")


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
        # Loading a real plugin can take far longer than the connect timeout.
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


def write_tone(path: Path, seconds: float = 0.6, rate: int = 44100) -> None:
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
    payload = raw[index + 8:]
    samples = struct.unpack(f"<{len(payload) // 4}f", payload)
    if not samples:
        return 0.0
    return math.sqrt(sum(x * x for x in samples) / len(samples))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", default=str(DEFAULT_ENGINE))
    parser.add_argument("--plugin", default=str(DEFAULT_PLUGIN))
    parser.add_argument("--port", type=int, default=9321)
    parser.add_argument("--max-params", type=int, default=16)
    args = parser.parse_args()

    engine_path = Path(args.engine)
    plugin_path = Path(args.plugin)
    if not engine_path.is_file():
        raise SystemExit(f"engine not found: {engine_path} (build with -DCASHOUT_ENGINE_VST3=ON)")
    if not plugin_path.exists():
        raise SystemExit(f"plugin not found: {plugin_path}")

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        tone = work / "tone.wav"
        rendered = work / "render.wav"
        write_tone(tone)

        engine = Engine(engine_path, args.port)
        try:
            print("tone:", engine.call(cmd="load", id="tone", path=str(tone)))
            print("clip:", engine.call(cmd="addClip", track=0, buffer="tone", start=0,
                                        trimStart=0, trimEnd=0.6, gain=1.0))
            print("play:", engine.call(cmd="play"))
            loaded = engine.call(cmd="insert", track=0, slot=0, path=str(plugin_path))
            print("plugin:", loaded)
            if not loaded.get("ok"):
                return 1

            params = engine.call(cmd="insertParams", track=0, slot=0)
            count = int(params.get("count") or 0)
            print(f"parameters: {count} from {params.get('name')}")
            probe = engine.call(cmd="insertProbe", track=0, slot=0)
            print(f"probe: count={probe.get('count')} before={probe.get('before')} after={probe.get('after')} slot0={probe.get('slot0')} slot8={probe.get('slot8')}")
            if count == 0:
                print("FAIL: the plugin reported no parameters")
                return 1
            for p in (params.get("parameters") or [])[:8]:
                print(f"  [{p['index']:>2}] id={p['id']:<8} {p['name']} = {float(p['value']):.3f}")

            for p in (params.get("parameters") or [])[: args.max_params]:
                levels = []
                for value in (0.15, 0.85):
                    engine.call(cmd="seek", seconds=0)
                    engine.call(cmd="insertParamId", track=0, slot=0, id=p["id"], value=value)
                    reply = engine.call(cmd="renderRack", path=str(rendered), seconds=0.6, bpm=120)
                    if not reply.get("ok"):
                        break
                    levels.append(read_rms(rendered))
                print(f"    {p['name']}: {['%.5f' % level for level in levels]}")
                if len(levels) < 2 or max(levels) < 1e-5:
                    continue
                change = abs(levels[0] - levels[1]) / max(levels[0], levels[1])
                if change > 0.01:
                    print(
                        f"PASS: parameter '{p['name']}' (id {p['id']}) changed the rendered RMS "
                        f"{levels[0]:.5f} -> {levels[1]:.5f} ({change * 100:.1f}%)"
                    )
                    return 0
            print("after:", engine.call(cmd="insertProbe", track=0, slot=0))
            print("FAIL: no parameter changed the rendered audio")
            return 1
        finally:
            engine.close()


if __name__ == "__main__":
    sys.exit(main())
