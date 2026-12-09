"""Maps the neutral FL Studio document into a Cashout project.

The native engine (through the reused LYNX FLP reader) produces a neutral
JSON description. This module is where Cashout decides what that means in
Cashout terms - which channels become rack channels, which FL patterns become
rack patterns, which playlist items become audio clips - and produces the
import report.

It is deliberately Python, and deliberately separate from the parser: the
mapping changes with Cashout's project model, while the FLP reading does not.
No AI system is involved.
"""
from __future__ import annotations

import shutil
import time
import uuid
from pathlib import Path
from typing import Any

from . import db

STEP_BEATS = 4  # a bar is four beats, so a 16-step bar is sixteenth notes
STEPS_PER_BAR = 16
PX_PER_SECOND = 40
PALETTE = ['#24e1c0', '#38bdf8', '#f0b429', '#34d399', '#f43f5e', '#a78bfa', '#fb923c', '#e879f9']


def _uuid() -> str:
    return str(uuid.uuid4())


def _channel_settings() -> dict:
    return {
        'volume': 1.0,
        'muted': False,
        'solo': False,
        'pan': 0.0,
        'eq': {'low': 0, 'mid': 0, 'high': 0},
        'comp': {'threshold': -24, 'ratio': 1},
        'reverb': {'mix': 0},
    }


def _master_settings() -> dict:
    settings = _channel_settings()
    settings.pop('pan')
    settings.pop('muted')
    settings.pop('solo')
    return settings


def _color(value: Any, fallback: str) -> str:
    try:
        number = int(value or 0) & 0xFFFFFF
    except (TypeError, ValueError):
        return fallback
    return f'#{number:06x}' if number else fallback


def _seconds(ticks: float, ppq: int, tempo: float) -> float:
    return max(0.0, float(ticks) / max(1, ppq) * 60.0 / max(1.0, tempo))


def _sanitize(name: str) -> str:
    keep = [c if (c.isalnum() or c in '-_ ') else '_' for c in name]
    return ''.join(keep).strip() or 'sample'


class _Samples:
    """Imports each FL sample once into the Cashout library."""

    def __init__(self, user_id: int | None) -> None:
        self.user_id = user_id
        self.by_path: dict[str, str | None] = {}
        self.missing: list[str] = []
        self.failed: list[str] = []

    def url_for(self, path: str) -> str | None:
        if not path:
            return None
        if path in self.by_path:
            return self.by_path[path]
        source = Path(path)
        if not source.is_file():
            self.by_path[path] = None
            if path not in self.missing:
                self.missing.append(path)
            return None
        stamp = time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())
        target = db.model_dir('upload') / f'{stamp}_{_sanitize(source.stem)}{source.suffix.lower() or ".wav"}'
        try:
            shutil.copy2(source, target)
            track_id = db.insert_track(
                model='upload',
                title=source.stem or 'FL sample',
                lyrics='',
                seed=None,
                duration_ms=None,
                wall_ms=None,
                params={'source': 'flp_import', 'original_path': str(source)},
                audio_path=target,
                abc_path=None,
                user_id=self.user_id,
            )
        except OSError:
            self.failed.append(path)
            self.by_path[path] = None
            return None
        url = f'/api/tracks/{track_id}/audio'
        self.by_path[path] = url
        return url


def _mixer_values(document: dict) -> dict[tuple[int, int], int]:
    values: dict[tuple[int, int], int] = {}
    for control in document.get('mixerControls') or []:
        try:
            values[(int(control['track']), int(control['param']))] = int(control['value'])
        except (KeyError, TypeError, ValueError):
            continue
    return values


# FL control parameters inside a mixer track (see flp::ControlId).
_MIXER_VOLUME = 0x1FC0
_MIXER_PAN = 0x1FC1


def _strip_from_mixer(values: dict[tuple[int, int], int], track: int) -> dict:
    """An FL mixer track's volume/pan as Cashout channel settings.

    FL's raw volume is 0..12800 and its fader is not Cashout's, so this is an
    approximation, reported as such: Cashout's own position-to-gain curve is
    applied to FL's normalized position.
    """
    settings = _channel_settings()
    raw_volume = values.get((track, _MIXER_VOLUME))
    raw_pan = values.get((track, _MIXER_PAN))
    if raw_volume is not None:
        position = max(0.0, min(1.0, raw_volume / 12800.0))
        settings['volume'] = round(position * position * 1.5, 4)
    if raw_pan is not None:
        settings['pan'] = round(max(-1.0, min(1.0, (raw_pan - 6400) / 6400.0)), 4)
    return settings


def build_project(document: dict, user_id: int | None = None) -> tuple[dict, dict]:
    """Returns (Cashout project document, import report)."""
    ppq = int(document.get('ppq') or 96)
    tempo = float(document.get('tempo') or 120.0)
    report: dict[str, Any] = {
        'format': 'cashout-flp-import-1',
        'sourceVersion': document.get('version') or '',
        'tempo': tempo,
        'channelsImported': 0,
        'channelsSkipped': [],
        'patternsImported': 0,
        'notesImported': 0,
        'audioClipsImported': 0,
        'patternClipsNotImported': 0,
        'missingSamples': [],
        'failedSamples': [],
        'approximated': [],
        'warnings': list(document.get('warnings') or [])[:40],
    }

    samples = _Samples(user_id)
    mixer = _mixer_values(document)

    # ── channels: a sampler with a real sample becomes a rack channel ──
    rack_channels: list[dict] = []
    channel_map: dict[int, dict] = {}
    for index, channel in enumerate(document.get('channels') or []):
        sample_url = samples.url_for(str(channel.get('samplePath') or ''))
        if sample_url is None:
            report['channelsSkipped'].append({
                'name': channel.get('name') or f'Channel {index}',
                'reason': 'no sample file' if not channel.get('samplePath') else 'sample not found',
            })
            continue
        settings = _channel_settings()
        settings['volume'] = round(max(0.0, min(1.5, float(channel.get('volume') or 10000) / 10000.0)), 4)
        settings['pan'] = round(max(-1.0, min(1.0, (float(channel.get('pan') or 6400) - 6400) / 6400.0)), 4)
        rack_channel = {
            'id': _uuid(),
            'name': str(channel.get('name') or f'Channel {index}'),
            'sourceUrl': sample_url,
            'steps': [],
            'settings': settings,
            'pitch': int(round(float(channel.get('pitchCents') or 0) / 100.0)),
            'color': _color(channel.get('color'), PALETTE[index % len(PALETTE)]),
            'enabled': bool(channel.get('enabled', True)),
        }
        channel_map[int(channel.get('index', index))] = rack_channel
        rack_channels.append(rack_channel)
        report['channelsImported'] += 1

    # ── patterns: one rack pattern each, notes keyed by rack channel ──
    ticks_per_step = ppq / STEP_BEATS
    rack_patterns: list[dict] = []
    longest_steps = STEPS_PER_BAR
    for pattern_index, pattern in enumerate(document.get('patterns') or []):
        data: dict[str, dict] = {}
        note_count = 0
        for note in pattern.get('notes') or []:
            channel = channel_map.get(int(note.get('channel', -1)))
            if channel is None:
                continue
            start = max(0.0, float(note.get('position') or 0) / ticks_per_step)
            length = max(0.25, float(note.get('length') or 0) / ticks_per_step) if note.get('length') else 0.5
            entry = data.setdefault(channel['id'], {'steps': [], 'notes': [], 'mode': 'notes'})
            entry['notes'].append({
                'id': _uuid(),
                'start': round(start, 4),
                'length': round(length, 4),
                'key': int(note.get('key') or 60),
                'velocity': round(max(0.05, min(1.0, float(note.get('velocity') or 100) / 128.0)), 4),
                'pan': round(max(-1.0, min(1.0, (float(note.get('pan') or 64) - 64) / 64.0)), 4),
                'detune': int(note.get('finePitch') or 120) - 120,
                'muted': bool(note.get('muted')),
            })
            note_count += 1
            longest_steps = max(longest_steps, int(start + length) + 1)
        report['notesImported'] += note_count
        report['patternsImported'] += 1
        rack_patterns.append({
            'id': _uuid(),
            'name': str(pattern.get('name') or f'Pattern {pattern_index + 1}'),
            'color': _color(pattern.get('color'), PALETTE[pattern_index % len(PALETTE)]),
            'data': data,
        })

    bars = max(1, (longest_steps + STEPS_PER_BAR - 1) // STEPS_PER_BAR)
    total_steps = bars * STEPS_PER_BAR
    for channel in rack_channels:
        channel['steps'] = [False] * total_steps
    for pattern in rack_patterns:
        for entry in pattern['data'].values():
            entry['steps'] = [False] * total_steps

    active = max(rack_patterns, key=lambda p: sum(len(v['notes']) for v in p['data'].values())) if rack_patterns else None
    if active is None:
        active = {'id': _uuid(), 'name': 'Pattern 1', 'color': PALETTE[0], 'data': {}}
        rack_patterns.append(active)
        report['patternsImported'] = 0

    # The rack edits the live channel data, so open on the note-heaviest
    # pattern and load it into the channels.
    for channel in rack_channels:
        entry = active['data'].get(channel['id'])
        if entry:
            channel['notes'] = [dict(n) for n in entry['notes']]
            channel['mode'] = 'notes'

    rack = {
        'channels': rack_channels,
        'stepsPerBar': STEPS_PER_BAR,
        'bars': bars,
        'swing': round(max(0.0, min(1.0, float(document.get('swing') or 0) / 128.0)), 4),
        'patterns': rack_patterns,
        'activePatternId': active['id'],
    }

    # ── playlist: tracks become lanes, audio channel clips become clips ──
    arrangement = (document.get('arrangements') or [{}])[0]
    tracks = arrangement.get('tracks') or []
    used_tracks = {int(item.get('track') or 0) for item in arrangement.get('items') or []}
    lanes: list[dict] = []
    lane_for_track: dict[int, dict] = {}
    for index, track in enumerate(tracks):
        track_index = int(track.get('index', index))
        # FL writes all 500 playlist tracks. Only the ones that carry a clip
        # or a name are real rows in this project; importing the rest would
        # bury the arrangement under hundreds of empty lanes.
        if track_index not in used_tracks and not str(track.get('name') or '').strip():
            continue
        if len(lanes) >= 128:
            break
        mixer_track = int(track.get('mixerTrack') or 0)
        settings = _strip_from_mixer(mixer, mixer_track)
        if track.get('enabled') is False:
            settings['muted'] = True
        lane = {
            'id': _uuid(),
            'name': str(track.get('name') or f'Track {index + 1}'),
            'clips': [],
            'settings': settings,
            'color': _color(track.get('color'), PALETTE[index % len(PALETTE)]),
        }
        lanes.append(lane)
        lane_for_track[track_index] = lane
    if not lanes:
        lanes = [{'id': _uuid(), 'name': 'Track 1', 'clips': [], 'settings': _channel_settings(), 'color': PALETTE[0]}]
        lane_for_track[0] = lanes[0]

    channels_by_index = {int(c.get('index', i)): c for i, c in enumerate(document.get('channels') or [])}
    for item in arrangement.get('items') or []:
        if item.get('kind') != 'channel':
            report['patternClipsNotImported'] += 1
            continue
        channel = channels_by_index.get(int(item.get('index', -1)))
        if channel is None:
            continue
        sample_url = samples.url_for(str(channel.get('samplePath') or ''))
        if sample_url is None:
            continue
        lane = lane_for_track.get(int(item.get('track') or 0))
        if lane is None:
            continue
        start = _seconds(float(item.get('position') or 0), ppq, tempo)
        length = max(0.01, _seconds(float(item.get('length') or 0), ppq, tempo))
        lane['clips'].append({
            'id': _uuid(),
            'sourceUrl': sample_url,
            'sourceLabel': str(channel.get('name') or 'FL channel'),
            'timelineStart': round(start, 4),
            'trimStart': 0.0,
            'trimEnd': round(length, 4),
            'gain': round(max(0.0, min(4.0, float(item.get('gain') if item.get('gain') not in (None, 'null') else 1))), 4),
            'muted': bool(item.get('muted')),
            'fadeIn': round(max(0.0, float(item.get('fadeInMs') or 0) / 1000.0), 4),
            'fadeOut': round(max(0.0, float(item.get('fadeOutMs') or 0) / 1000.0), 4),
        })
        report['audioClipsImported'] += 1

    project = {
        'version': 2,
        'lanes': lanes,
        'master': _master_settings(),
        'pxPerSecond': PX_PER_SECOND,
        'bpm': round(tempo, 3),
        'loop': {'enabled': False, 'startSec': 0, 'endSec': 0},
        'rack': rack,
        'markers': [],
        'automation': [],
        'importReport': report,
    }

    report['missingSamples'] = samples.missing
    report['failedSamples'] = samples.failed
    report['approximated'] = [
        'mixer volume and pan use Cashout\'s fader curve on FL\'s raw values',
        'note fine pitch is mapped from FL\'s 0..255 value around 120',
        'pattern clips in the playlist are not placed (patterns are in the rack)',
        'channel clips use their full sample from the clip start; FL trim offsets are not applied',
    ]
    return project, report
