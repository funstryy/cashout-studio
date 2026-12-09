import { describe, expect, it } from 'vitest'
import { applyInstrumentPreset, channelInstrument, normalizeInstrument } from '../instrumentModel'
import type { RackChannel } from '../timelineTypes'

describe('normalizeInstrument', () => {
  it('fills a complete default for an empty channel', () => {
    const state = normalizeInstrument(undefined)
    expect(state.kind).toBe('sampler')
    expect(state.cutoff).toBe(4000)
    expect(state.attack).toBeGreaterThan(0)
  })

  it('clamps values to what the engine accepts', () => {
    const state = normalizeInstrument({ kind: 'synth', cutoff: 999999, resonance: -5, waveform: 9, sustain: 3 })
    expect(state.cutoff).toBe(20000)
    expect(state.resonance).toBe(0)
    expect(state.waveform).toBe(3)
    expect(state.sustain).toBe(1)
  })

  it('falls back on non-numeric and unknown kinds, without dropping unknown keys', () => {
    const state = normalizeInstrument({ kind: 'theremin', cutoff: 'loud', futureParam: 7 } as never)
    expect(state.kind).toBe('sampler')
    expect(state.cutoff).toBe(4000)
    expect((state as unknown as Record<string, unknown>).futureParam).toBe(7)
  })
})

describe('channel integration', () => {
  const channel = { id: 'c', name: 'Lead', sourceUrl: '/a', steps: [], settings: {} } as unknown as RackChannel

  it('reads a channel with no instrument as the default', () => {
    expect(channelInstrument(channel).kind).toBe('sampler')
  })

  it('applies a preset by replacing the state', () => {
    applyInstrumentPreset(channel, { kind: 'synth', cutoff: 800, waveform: 1 })
    expect(channel.instrument?.kind).toBe('synth')
    expect(channel.instrument?.cutoff).toBe(800)
    expect(channel.instrument?.waveform).toBe(1)
  })
})
