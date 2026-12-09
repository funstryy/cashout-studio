/**
 * The instrument state a rack channel carries.
 *
 * Normalization is the single place that decides defaults and limits, so the
 * engine, the preset store and the editor cannot disagree about what a valid
 * state is. Unknown keys are kept: a project saved by a newer build must not
 * lose its extra parameters when an older one opens and re-saves it.
 */
import type { NativeInstrumentState, RackChannel } from './timelineTypes'

export const INSTRUMENT_DEFAULTS: NativeInstrumentState = {
  kind: 'sampler',
  waveform: 2,
  octave: 0,
  detuneCents: 8,
  attack: 0.005,
  decay: 0.12,
  sustain: 0.7,
  release: 0.18,
  cutoff: 4000,
  resonance: 0.7,
  filterType: 0,
  gain: 0.7,
  pitchSemitones: 0,
}

function bounded(value: unknown, fallback: number, low: number, high: number): number {
  const number = Number(value)
  return Number.isFinite(number) ? Math.max(low, Math.min(high, number)) : fallback
}

export function normalizeInstrument(raw: unknown): NativeInstrumentState {
  const source = (raw && typeof raw === 'object' ? raw : {}) as Partial<NativeInstrumentState>
  return {
    ...(source as NativeInstrumentState),
    kind: source.kind === 'synth' ? 'synth' : 'sampler',
    waveform: Math.round(bounded(source.waveform, 2, 0, 3)),
    octave: Math.round(bounded(source.octave, 0, -4, 4)),
    detuneCents: bounded(source.detuneCents, 8, 0, 100),
    attack: bounded(source.attack, 0.005, 0.0005, 10),
    decay: bounded(source.decay, 0.12, 0.0005, 10),
    sustain: bounded(source.sustain, 0.7, 0, 1),
    release: bounded(source.release, 0.18, 0.0005, 10),
    cutoff: bounded(source.cutoff, 4000, 20, 20000),
    resonance: bounded(source.resonance, 0.7, 0, 1),
    filterType: Math.round(bounded(source.filterType, 0, 0, 2)),
    gain: bounded(source.gain, 0.7, 0, 2),
    pitchSemitones: bounded(source.pitchSemitones, 0, -48, 48),
  }
}

/** The channel's current instrument, always a complete state. */
export function channelInstrument(channel: RackChannel): NativeInstrumentState {
  return normalizeInstrument(channel.instrument)
}

/** Applies a preset's state to a channel (presets store the same shape). */
export function applyInstrumentPreset(channel: RackChannel, state: unknown): NativeInstrumentState {
  channel.instrument = normalizeInstrument(state)
  return channel.instrument
}

export const WAVEFORM_NAMES = ['Sine', 'Triangle', 'Saw', 'Square'] as const
export const FILTER_NAMES = ['Low-pass', 'High-pass', 'Band-pass'] as const
