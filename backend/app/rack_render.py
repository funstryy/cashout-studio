"""Renders a Channel Rack pattern through Cashout's native engine.

This is the bridge between the rack document the UI edits and the native
sequencer (`engine/src/sequencer.*`): it loads each channel's sample into the
engine, programs the pattern, and asks the engine to render it offline to a
WAV. The result joins the track library like any other audio.

It is deliberately not a second engine: the command sequence is the engine's
own protocol, and the offline renderer runs the same mixer and sequencer the
audio device runs.

What the native rack supports today: sampler channels, note step/length/key/
velocity, swing, looping. Per-note pan and fine pitch are Web-Audio-only at
the moment and are reported as approximated rather than silently dropped.
"""
from __future__ import annotations

import re
import time
from pathlib import Path

from . import db, native_engine

_TRACK_URL = re.compile(r"/api/tracks/(\d+)/audio")
_MAX_SECONDS = 600.0


def _sanitize(name: str) -> str:
    keep = [c if (c.isalnum() or c in "-_ ") else "_" for c in name]
    return "".join(keep).strip() or "pattern"


def _must(reply: dict, what: str) -> dict:
    """Engine commands answer with a status object; a refusal is an error."""
    if not reply.get("ok"):
        raise ValueError(f"{what}: {reply.get('error') or 'the engine refused it'}")
    return reply


def track_id_from_url(url: str) -> int | None:
    match = _TRACK_URL.search(url or "")
    return int(match.group(1)) if match else None


def channel_events(channel: dict, total_steps: int) -> list[dict]:
    """The notes a channel contributes to the native pattern.

    Note channels use their notes. Step channels become one note per lit
    step at the channel's pitch, with the step's velocity - the native
    sampler is the same instrument either way.
    """
    pitch = int(channel.get("pitch") or 0)
    notes = channel.get("notes") or []
    mode = channel.get("mode") or ("notes" if notes else "steps")
    if mode == "notes":
        events = []
        for note in notes:
            if note.get("muted"):
                continue
            events.append({
                "step": max(0.0, float(note.get("start") or 0)),
                "key": int(note.get("key") or 60),
                "velocity": max(0.0, min(1.0, float(note.get("velocity") or 1))),
                "length": max(0.0, float(note.get("length") or 0)),
            })
        return events

    velocities = channel.get("stepVelocity") or []
    events = []
    for index, on in enumerate(channel.get("steps") or []):
        if not on or index >= total_steps:
            continue
        events.append({
            "step": float(index),
            "key": 60 + pitch,
            "velocity": max(0.0, min(1.0, float(velocities[index]) if index < len(velocities) else 1.0)),
            "length": 0.0,
        })
    return events


def sync_rack(rack: dict, bpm: float) -> dict:
    """Programs the native engine from a rack document. Returns a summary."""
    engine = native_engine.engine
    steps_per_bar = max(1, int(rack.get("stepsPerBar") or 16))
    bars = max(1, int(rack.get("bars") or 1))
    total_steps = steps_per_bar * bars
    swing = max(0.0, min(1.0, float(rack.get("swing") or 0)))

    playable: list[tuple[int, dict]] = []
    missing: list[str] = []
    for index, channel in enumerate(rack.get("channels") or []):
        if index >= 128:
            break
        settings = channel.get("settings") or {}
        track_id = track_id_from_url(str(channel.get("sourceUrl") or ""))
        row = db.get_track(track_id) if track_id is not None else None
        path = Path(row["audio_path"]) if row else None
        if path is None or not path.is_file():
            missing.append(str(channel.get("name") or f"Channel {index}"))
            continue

        buffer_id = f"rack-{index}"
        _must(engine.call(cmd="load", id=buffer_id, path=str(path)), "load the sample")
        _must(
            engine.call(
                cmd="track", index=index,
                gain=float(settings.get("volume", 1.0)),
                pan=float(settings.get("pan", 0.0)),
                mute=bool(settings.get("muted", False)),
                solo=bool(settings.get("solo", False)),
                armed=False,
            ),
            "set the channel strip",
        )
        _must(
            engine.call(
                cmd="rackChannel", channel=index, id=buffer_id, mixerTrack=index,
                gain=1.0, pan=0.0, enabled=channel.get("enabled", True) is not False,
            ),
            "assign the instrument",
        )
        playable.append((index, channel))

    _must(engine.call(cmd="patternConfig", stepsPerBar=steps_per_bar, bars=bars, swing=swing), "configure the pattern")
    _must(engine.call(cmd="patternClear", channel=-1), "clear the pattern")
    _must(engine.call(cmd="tempo", bpm=float(bpm)), "set the tempo")

    note_count = 0
    approximated: set[str] = set()
    for index, channel in playable:
        for event in channel_events(channel, total_steps):
            _must(
                engine.call(
                    cmd="patternNote", channel=index,
                    step=event["step"], key=event["key"],
                    velocity=event["velocity"], length=event["length"],
                ),
                "write a note",
            )
            note_count += 1
        for note in channel.get("notes") or []:
            if note.get("pan") or note.get("detune"):
                approximated.add("per-note pan and fine pitch play in the Web engine only")

    return {
        "channels": len(playable),
        "notes": note_count,
        "steps": total_steps,
        "missingSamples": missing,
        "approximated": sorted(approximated),
    }


def render_rack(rack: dict, bpm: float, repeats: int = 1, title: str = "Pattern") -> dict:
    """Programs the pattern, renders it offline and adds the WAV to the library."""
    if not rack.get("channels"):
        raise ValueError("the rack has no channels")

    bpm = max(20.0, min(300.0, float(bpm)))
    bars = max(1, int(rack.get("bars") or 1))
    seconds = min(_MAX_SECONDS, (60.0 / bpm) * 4.0 * bars * max(1, repeats))

    summary = sync_rack(rack, bpm)

    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    target = db.model_dir("upload") / f"{stamp}_{_sanitize(title)}.wav"
    engine = native_engine.engine
    _must(engine.call(cmd="rackPlay", play=True), "start the pattern")
    try:
        reply = engine.call(cmd="renderRack", path=str(target), seconds=seconds, bpm=bpm)
    finally:
        engine.call(cmd="rackPlay", play=False)

    if not reply.get("ok") or not target.is_file():
        target.unlink(missing_ok=True)
        raise ValueError(reply.get("error") or "the engine did not produce audio")

    track_id = db.insert_track(
        model="upload",
        title=title,
        lyrics="",
        seed=None,
        duration_ms=seconds * 1000.0,
        wall_ms=None,
        params={"source": "native_rack_render", **summary},
        audio_path=target,
        abc_path=None,
    )
    return {
        "id": track_id,
        "title": title,
        "audio_url": f"/api/tracks/{track_id}/audio",
        "seconds": seconds,
        **summary,
    }
