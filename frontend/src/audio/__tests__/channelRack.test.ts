import { describe, expect, it } from 'vitest'
import {
  activatePattern,
  addPattern,
  capturePattern,
  duplicatePattern,
  ensurePatterns,
  removePattern,
  stepTime,
  channelHits,
} from '../channelRack'
import type { ChannelRack } from '../timelineTypes'
import type { RackChannel } from '../timelineTypes'
import { defaultChannelSettings } from '../mixerEngine'

function channel(overrides: Partial<RackChannel> = {}): RackChannel {
  return {
    id: 'c1',
    name: 'Test',
    sourceUrl: '/api/tracks/1/audio',
    steps: [true, false, true, false],
    settings: defaultChannelSettings(),
    pitch: 0,
    ...overrides,
  }
}

function rack(): ChannelRack {
  return {
    channels: [channel({ steps: [false, false, false, false] })],
    stepsPerBar: 4,
    bars: 1,
  }
}

describe('stepTime', () => {
  it('leaves the grid straight without swing', () => {
    expect(stepTime(0, 0.1, 0)).toBeCloseTo(0)
    expect(stepTime(1, 0.1, 0)).toBeCloseTo(0.1)
    expect(stepTime(2, 0.1, 0)).toBeCloseTo(0.2)
  })

  it('pushes only the odd steps late, by at most half a step', () => {
    expect(stepTime(0, 0.1, 1)).toBeCloseTo(0)
    expect(stepTime(1, 0.1, 1)).toBeCloseTo(0.15)
    expect(stepTime(2, 0.1, 1)).toBeCloseTo(0.2)
    expect(stepTime(3, 0.1, 0.5)).toBeCloseTo(0.325)
  })
})

describe('channelHits', () => {
  it('plays the steps that are on', () => {
    const hits = channelHits(channel(), 4)
    expect(hits.map((h) => h.step)).toEqual([0, 2])
    expect(hits.every((h) => h.gain === 1)).toBe(true)
  })

  it('carries per-step velocity into the hit gain', () => {
    const hits = channelHits(channel({ stepVelocity: [0.5, 1, 1, 1] }), 4)
    expect(hits[0].gain).toBeCloseTo(0.5)
  })

  it('is silent when the channel is disabled', () => {
    expect(channelHits(channel({ enabled: false }), 4)).toEqual([])
  })

  it('carries note velocity, pan and mute, and drops muted notes', () => {
    const hits = channelHits(
      channel({
        mode: 'notes',
        notes: [
          { id: 'a', start: 0, length: 1, key: 60, velocity: 0.6, pan: -0.5 },
          { id: 'b', start: 1, length: 1, key: 60, velocity: 1, muted: true },
        ],
      }),
      4,
    )
    expect(hits).toHaveLength(1)
    expect(hits[0].gain).toBeCloseTo(0.6)
    expect(hits[0].pan).toBeCloseTo(-0.5)
  })

  it('turns fine pitch into playback rate', () => {
    const base = channelHits(channel({ mode: 'notes', notes: [{ id: 'a', start: 0, length: 1, key: 60, velocity: 1 }] }), 4)
    const octave = channelHits(channel({ mode: 'notes', notes: [{ id: 'a', start: 0, length: 1, key: 72, velocity: 1 }] }), 4)
    // 1200 cents of detune must equal the octave key exactly.
    const detuned = channelHits(channel({ mode: 'notes', notes: [{ id: 'a', start: 0, length: 1, key: 60, velocity: 1, detune: 1200 }] }), 4)
    expect(octave[0].rate / base[0].rate).toBeCloseTo(2, 5)
    expect(detuned[0].rate).toBeCloseTo(octave[0].rate, 5)
  })
})

describe('rack patterns', () => {
  it('captures the live rack and restores it when switching back', () => {
    const r = rack()
    ensurePatterns(r)
    const first = r.activePatternId!
    r.channels[0].steps[0] = true
    capturePattern(r)

    const second = addPattern(r) // captures pattern 1, starts pattern 2 empty
    expect(r.channels[0].steps.every((on) => !on)).toBe(true)
    r.channels[0].steps[2] = true
    capturePattern(r)

    activatePattern(r, first)
    expect(r.channels[0].steps).toEqual([true, false, false, false])

    activatePattern(r, second.id)
    expect(r.channels[0].steps).toEqual([false, false, true, false])
  })

  it('duplicates the active pattern without sharing arrays', () => {
    const r = rack()
    ensurePatterns(r)
    r.channels[0].steps[1] = true
    capturePattern(r)
    const copy = duplicatePattern(r)!
    expect(r.activePatternId).toBe(copy.id)
    expect(r.channels[0].steps[1]).toBe(true)
    r.channels[0].steps[1] = false
    capturePattern(r)
    // The original pattern is untouched by editing the copy.
    const first = r.patterns!.find((p) => p.id !== copy.id)!
    expect(first.data['c1'].steps[1]).toBe(true)
  })

  it('keeps at least one pattern', () => {
    const r = rack()
    ensurePatterns(r)
    removePattern(r, r.activePatternId!)
    expect(r.patterns).toHaveLength(1)
  })

  it('pads pattern data when the grid grew', () => {
    const r = rack()
    ensurePatterns(r)
    r.channels[0].steps[0] = true
    capturePattern(r)
    r.bars = 2
    r.channels[0].steps = [true, false, false, false, false, false, false, false]
    activatePattern(r, r.activePatternId!)
    expect(r.channels[0].steps).toHaveLength(8)
    expect(r.channels[0].steps[0]).toBe(true)
  })
})
