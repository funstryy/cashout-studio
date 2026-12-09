#!/usr/bin/env python3
"""Offline verification for the ordinary DAW workflows.

    python scripts/verify_offline.py

Starts the backend (and through it the native engine) with every outbound
HTTP proxy pointed at a dead port, so any attempt to reach the network fails
while loopback keeps working. Then it exercises the workflows that must not
need the internet: serving the app, creating/saving/reopening a project,
editing automation, rendering a synth + effect + automation through the native
engine, reading the rendered WAV and enumerating MIDI devices.

This is a deterministic simulation of "no network", not an unplugged cable:
fully disconnecting the machine is a manual step (the report says so).
"""
from __future__ import annotations

import json
import math
import os
import socket
import struct
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BACKEND = ROOT / "backend"
PORT = 9018
BASE = f"http://127.0.0.1:{PORT}"

failures: list[str] = []


def check(name: str, condition: bool, detail: str = "") -> None:
    print(f"{'ok  ' if condition else 'FAIL'} {name}{(' - ' + detail) if detail else ''}")
    if not condition:
        failures.append(name)


def request(path: str, data: dict | None = None, method: str | None = None):
    url = BASE + path
    if data is None:
        req = urllib.request.Request(url, method=method or "GET")
    else:
        req = urllib.request.Request(
            url, data=json.dumps(data).encode(), headers={"Content-Type": "application/json"},
            method=method or "POST",
        )
    with urllib.request.urlopen(req, timeout=120) as response:
        body = response.read()
        content_type = response.headers.get("Content-Type", "")
        if "application/json" in content_type:
            return json.loads(body.decode())
        return body


def wav_rms(raw: bytes) -> float:
    index = raw.find(b"data")
    if index < 0:
        return 0.0
    payload = raw[index + 8:]
    samples = struct.unpack(f"<{len(payload) // 4}f", payload)
    if not samples:
        return 0.0
    return math.sqrt(sum(sample * sample for sample in samples) / len(samples))


def port_free(port: int) -> bool:
    with socket.socket() as probe:
        try:
            probe.bind(("127.0.0.1", port))
            return True
        except OSError:
            return False


def main() -> int:
    if not port_free(PORT):
        print(f"port {PORT} is in use")
        return 1

    env = os.environ.copy()
    # Every outbound request dies; loopback is exempt.
    for key in ("HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "http_proxy", "https_proxy", "all_proxy"):
        env[key] = "http://127.0.0.1:9"
    env["NO_PROXY"] = env["no_proxy"] = "127.0.0.1,localhost"

    server = subprocess.Popen(
        [sys.executable, "-m", "uvicorn", "app.main:app", "--host", "127.0.0.1", "--port", str(PORT)],
        cwd=str(BACKEND), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    try:
        deadline = time.time() + 60
        while time.time() < deadline:
            try:
                request("/api/edition")
                break
            except Exception:
                time.sleep(0.5)
        else:
            print("the backend did not start")
            return 1

        # 1. The application itself is served locally.
        page = request("/")
        check("frontend served from disk", b"Cashout" in page or b"cashout" in page.lower())

        # 2. Project create / save / reopen.
        created = request("/api/projects", {"name": "Offline check", "data": {
            "version": 2, "lanes": [], "master": {}, "pxPerSecond": 40,
        }})
        project_id = created["id"]
        check("project created", isinstance(project_id, int))

        automation = [{
            "id": "a1", "target": "instrument:0:cutoff", "startSec": 0, "lengthSec": 2,
            "loop": False, "enabled": True,
            "points": [{"position": 0, "value": 0.1, "curve": "linear"},
                       {"position": 1, "value": 0.9, "curve": "smooth"}],
        }]
        request(f"/api/projects/{project_id}", {
            "name": "Offline check",
            "data": {"version": 2, "lanes": [], "master": {}, "pxPerSecond": 40,
                     "bpm": 120, "automation": automation},
        }, method="PUT")
        reopened = request(f"/api/projects/{project_id}")
        check("project saved and reopened", reopened["data"].get("automation") == automation)

        # 3. Native render: synth + effect + automation, no network.
        rack = {
            "channels": [{
                "id": "c1", "name": "Synth", "sourceUrl": "", "steps": [False] * 16,
                "settings": {"volume": 1.0, "pan": 0.0, "muted": False, "solo": False},
                "instrument": {"kind": "synth", "waveform": 2, "cutoff": 1200, "release": 0.2},
                "notes": [{"id": "n1", "start": 0, "length": 8, "key": 60, "velocity": 0.9}],
                "mode": "notes", "enabled": True,
            }],
            "stepsPerBar": 16, "bars": 1, "swing": 0.0,
            "patterns": [], "activePatternId": "",
        }
        lanes = [{"id": "l1", "name": "Synth", "clips": [], "settings": {},
                  "liveInserts": [{"id": "fx1", "kind": "filter", "values": {"freq": 900, "q": 1.2, "type": 0}}]}]
        rendered = request("/api/engine/rack/render", {
            "rack": rack, "lanes": lanes, "automation": automation,
            "bpm": 120, "repeats": 1, "title": "Offline render",
        })
        check("native render produced a track", rendered.get("id") is not None)
        check("automation was applied", rendered.get("automationClips") == 1)
        check("native effect was applied", rendered.get("effects") == 1)
        audio = request(f"/api/tracks/{rendered['id']}/audio")
        check("rendered WAV is readable", len(audio) > 44 and wav_rms(audio) > 0.0005,
              f"{len(audio)} bytes, rms {wav_rms(audio):.5f}")

        # 4. MIDI device enumeration is local.
        devices = request("/api/engine/midi/devices")
        check("midi devices enumerated offline", "devices" in devices,
              f"{len(devices.get('devices', []))} device(s)")

        # 5. Edition info is local.
        edition = request("/api/edition")
        check("edition reported offline", edition.get("edition") in ("core", "producer", "complete"))
    finally:
        server.terminate()
        try:
            server.wait(timeout=20)
        except subprocess.TimeoutExpired:
            server.kill()

    print()
    if failures:
        print(f"{len(failures)} check(s) failed: {', '.join(failures)}")
        return 1
    print("all offline checks passed (outbound HTTP blocked, loopback only)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
