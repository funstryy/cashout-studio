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

# Cashout's instrument parameter names -> the engine's InstrumentParam indices.
_INSTRUMENT_PARAMS = {
    "waveform": 0,
    "octave": 1,
    "detuneCents": 2,
    "attack": 3,
    "decay": 4,
    "sustain": 5,
    "release": 6,
    "cutoff": 7,
    "resonance": 8,
    "filterType": 9,
    "gain": 10,
    "pitchSemitones": 11,
}

# Web insert effect -> (native effect id, {web parameter: native index}).
# The two libraries are not the same set, so anything absent here is reported
# instead of being silently dropped.
_EFFECT_MAP: dict[str, tuple[str, dict[str, int]]] = {
    "filter": ("filter", {"freq": 0, "q": 1, "type": 2}),
    "drive": ("distortion", {"amount": 0, "mix": 1}),
    "delay": ("delay", {"time": 0, "feedback": 1, "mix": 2}),
    "reverb": ("reverb", {"size": 0, "mix": 1}),
    "compressor": ("compressor", {"threshold": 0, "ratio": 1, "attack": 2, "release": 3}),
    "chorus": ("chorus", {"rate": 0, "depth": 1, "mix": 2}),
    "pan": ("stereo", {"pan": 1}),
}

# Automation target strings (see the frontend's AutomationClip):
#   instrument:<channel>:<param>   effect:<track>:<slot>:<param>
#   mixer:<track>:volume|pan       insert-bypass:<track>:<slot>
_AUTOMATION_TARGET = re.compile(
    r"^(instrument|effect|mixer|insert-bypass):(\d+)(?::(\d+))?(?::([A-Za-z0-9_]+))?$"
)
_CURVE_INDEX = {"step": 0, "linear": 1, "smooth": 2}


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
        instrument = channel.get("instrument") or {}
        is_synth = instrument.get("kind") == "synth"
        track_id = track_id_from_url(str(channel.get("sourceUrl") or ""))
        row = db.get_track(track_id) if track_id is not None else None
        path = Path(row["audio_path"]) if row else None

        # The synth needs no sample; the sampler does.
        if not is_synth and (path is None or not path.is_file()):
            missing.append(str(channel.get("name") or f"Channel {index}"))
            continue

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

        if is_synth:
            _must(
                engine.call(
                    cmd="rackSynth", channel=index, mixerTrack=index,
                    gain=1.0, pan=0.0, enabled=channel.get("enabled", True) is not False,
                ),
                "assign the synth",
            )
        else:
            buffer_id = f"rack-{index}"
            _must(engine.call(cmd="load", id=buffer_id, path=str(path)), "load the sample")
            _must(
                engine.call(
                    cmd="rackChannel", channel=index, id=buffer_id, mixerTrack=index,
                    gain=1.0, pan=0.0, enabled=channel.get("enabled", True) is not False,
                ),
                "assign the instrument",
            )

        # The saved instrument state is replayed onto the fresh instrument.
        for name, value in instrument.items():
            if name == "kind" or name not in _INSTRUMENT_PARAMS:
                continue
            _must(
                engine.call(cmd="instrumentParam", channel=index,
                            param=_INSTRUMENT_PARAMS[name], value=float(value)),
                "set an instrument parameter",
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


def apply_lane_effects(lanes: list[dict]) -> dict:
    """Rebuilds each lane's saved insert chain in the native mixer.

    The Web insert library and the native effect library are not the same
    set; what has no counterpart is reported, not silently omitted.
    """
    engine = native_engine.engine
    count = 0
    unsupported: list[str] = []
    for lane_index, lane in enumerate(lanes or []):
        for slot, effect in enumerate(lane.get("liveInserts") or []):
            kind = str(effect.get("kind") or "")
            mapped = _EFFECT_MAP.get(kind)
            if mapped is None:
                unsupported.append(kind)
                continue
            native_kind, params = mapped
            _must(engine.call(cmd="insertNative", track=lane_index, slot=slot, kind=native_kind), "create an effect")
            for key, value in (effect.get("values") or {}).items():
                if key in params:
                    _must(
                        engine.call(cmd="insertParam", track=lane_index, slot=slot,
                                    param=params[key], value=float(value)),
                        "set an effect parameter",
                    )
            if effect.get("bypassed"):
                engine.call(cmd="insertBypass", track=lane_index, slot=slot, bypass=True)
            count += 1
    return {"effects": count, "unsupportedEffects": unsupported}


def apply_sidechains(lanes: list[dict]) -> dict:
    """Assigns each lane insert's saved sidechain key in the native mixer.

    The key is a track (lane) index and must be earlier than the destination;
    anything else is reported rather than sent to an engine that refuses it.
    """
    engine = native_engine.engine
    assigned = 0
    rejected: list[dict] = []
    for lane_index, lane in enumerate(lanes or []):
        for slot, source in (lane.get("sidechains") or {}).items():
            destination = int(lane_index)
            origin = int(source)
            if origin < 0 or origin >= destination:
                rejected.append({"lane": destination, "slot": int(slot), "source": origin})
                continue
            _must(
                engine.call(cmd="sidechain", track=destination, slot=int(slot), source=origin),
                "assign a sidechain",
            )
            assigned += 1
    return {"sidechains": assigned, "rejectedSidechains": rejected}


def apply_automation(clips: list[dict]) -> dict:
    """Rebuilds the project's automation clips in the native engine.

    Target strings are parsed here, on the Cashout side, so the engine only
    sees resolved parameter addresses. A target that cannot be resolved is
    reported and its clip skipped - never silently dropped from the project.
    """
    engine = native_engine.engine
    count = 0
    unsupported: list[str] = []
    for index, clip in enumerate(clips or []):
        target = str(clip.get("target") or "")
        match = _AUTOMATION_TARGET.match(target)
        if match is None:
            unsupported.append(target)
            continue
        kind, first, second, last = match.group(1), match.group(2), match.group(3), match.group(4)
        if kind == "instrument":
            automation_kind, track, slot = 0, int(first), 0
            param = _INSTRUMENT_PARAMS.get(last or "", 0)
        elif kind == "effect":
            automation_kind, track, slot = 1, int(first), int(second or 0)
            param = int(last or 0)
        elif kind == "mixer":
            automation_kind = 3 if last == "pan" else 2
            track, slot, param = int(first), 0, 0
        else:  # insert-bypass
            automation_kind, track, slot, param = 4, int(first), int(second or 0), 0

        lane_id = index + 1
        _must(
            engine.call(
                cmd="autoLane", id=lane_id, kind=automation_kind, track=track, slot=slot,
                param=param, start=float(clip.get("startSec") or 0),
                length=float(clip.get("lengthSec") or 1),
                loop=bool(clip.get("loop", True)), enabled=bool(clip.get("enabled", True)),
            ),
            "create an automation lane",
        )
        for point in clip.get("points") or []:
            _must(
                engine.call(
                    cmd="autoPoint", id=lane_id,
                    position=max(0.0, min(1.0, float(point.get("position") or 0))),
                    value=float(point.get("value") or 0),
                    curve=_CURVE_INDEX.get(str(point.get("curve") or "linear"), 1),
                ),
                "write an automation point",
            )
        count += 1
    return {"automationClips": count, "unsupportedAutomationTargets": unsupported}


def render_rack(rack: dict, bpm: float, repeats: int = 1, title: str = "Pattern",
                lanes: list[dict] | None = None, automation: list[dict] | None = None) -> dict:
    """Programs the pattern, renders it offline and adds the WAV to the library."""
    if not rack.get("channels"):
        raise ValueError("the rack has no channels")

    bpm = max(20.0, min(300.0, float(bpm)))
    bars = max(1, int(rack.get("bars") or 1))
    seconds = min(_MAX_SECONDS, (60.0 / bpm) * 4.0 * bars * max(1, repeats))

    summary = sync_rack(rack, bpm)
    summary.update(apply_lane_effects(lanes or []))
    summary.update(apply_sidechains(lanes or []))
    summary.update(apply_automation(automation or []))

    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    target = db.model_dir("upload") / f"{stamp}_{_sanitize(title)}.wav"
    engine = native_engine.engine
    # Deterministic renders: stop first so starting always resets the pattern
    # clock to zero. Without this, a second render of the same rack begins
    # wherever the previous one ended - past the end of its automation clips.
    _must(engine.call(cmd="rackPlay", play=False), "stop the pattern")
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
