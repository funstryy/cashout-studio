import { describe, expect, it } from 'vitest'
import {
  addPoint,
  buildAutomationTargets,
  createAutomationClip,
  evaluateClip,
  interpolate,
  moveClip,
  movePoint,
  removePoint,
  resizeClip,
} from '../automationModel'
import type { TimelineProject } from '../timelineTypes'

const project = {
  version: 2,
  lanes: [
    {
      id: 'l1',
      name: 'Lead',
      clips: [],
      settings: {},
      liveInserts: [{ id: 'fx', kind: 'filter', values: {} }],
    },
  ],
  master: {},
  pxPerSecond: 40,
  rack: {
    channels: [{ id: 'c1', name: 'Bass', sourceUrl: '/a', steps: [], settings: {} }],
    stepsPerBar: 16,
    bars: 1,
  },
} as unknown as TimelineProject

describe('automation targets', () => {
  it('only offers parameters that exist in the project', () => {
    const targets = buildAutomationTargets(project)
    const ids = targets.map((t) => t.id)
    expect(ids).toContain('instrument:0:cutoff')
    expect(ids).toContain('mixer:0:volume')
    expect(ids).toContain('insert-bypass:0:0')
    expect(ids.some((id) => id.startsWith('instrument:1:'))).toBe(false)
  })
})

describe('interpolation', () => {
  it('matches the engine: step, linear, smooth', () => {
    expect(interpolate(0, 1, 0.5, 'step')).toBe(0)
    expect(interpolate(0, 1, 0.5, 'linear')).toBeCloseTo(0.5)
    expect(interpolate(0, 1, 0.5, 'smooth')).toBeCloseTo(0.5)
    expect(interpolate(0, 1, 0.25, 'smooth')).toBeCloseTo(0.15625)
  })
})

describe('evaluateClip', () => {
  it('reads the curve inside the clip and nothing outside it', () => {
    const clip = createAutomationClip('instrument:0:cutoff', 2, 4)
    clip.points = [
      { position: 0, value: 0, curve: 'linear' },
      { position: 1, value: 1, curve: 'linear' },
    ]
    expect(evaluateClip(clip, 1)).toBeNull()
    expect(evaluateClip(clip, 4)).toBeCloseTo(0.5)
    expect(evaluateClip(clip, 6)).toBeCloseTo(1)
    expect(evaluateClip(clip, 7)).toBeNull()
  })

  it('wraps when the clip loops', () => {
    const clip = createAutomationClip('mixer:0:pan', 0, 2)
    clip.loop = true
    clip.points = [
      { position: 0, value: 0, curve: 'linear' },
      { position: 1, value: 1, curve: 'linear' },
    ]
    expect(evaluateClip(clip, 2.5)).toBeCloseTo(0.25)
    expect(evaluateClip(clip, 4.5)).toBeCloseTo(0.25)
  })

  it('returns nothing when disabled', () => {
    const clip = createAutomationClip('mixer:0:volume', 0)
    clip.enabled = false
    expect(evaluateClip(clip, 1)).toBeNull()
  })
})

describe('point editing', () => {
  it('adds points in order', () => {
    const clip = createAutomationClip('mixer:0:volume', 0)
    addPoint(clip, 0.8, 0.9)
    addPoint(clip, 0.2, 0.1)
    expect(clip.points.map((p) => p.position)).toEqual([0, 0.2, 0.8, 1])
  })

  it('clamps and re-sorts when a point is moved', () => {
    const clip = createAutomationClip('mixer:0:volume', 0)
    addPoint(clip, 0.5, 0.5)
    movePoint(clip, 1, 2, -1)
    // Clamped to (1, 0); it ties with the endpoint at position 1.
    expect(clip.points.some((p) => p.position === 1 && p.value === 0)).toBe(true)
    expect(clip.points.map((p) => p.position)).toEqual([0, 1, 1])
  })

  it('never removes the last two points', () => {
    const clip = createAutomationClip('mixer:0:volume', 0)
    removePoint(clip, 0)
    expect(clip.points).toHaveLength(2)
  })

  it('moves and resizes a clip with sane bounds', () => {
    const clip = createAutomationClip('mixer:0:volume', 2, 4)
    moveClip(clip, -3)
    expect(clip.startSec).toBe(0)
    resizeClip(clip, 0)
    expect(clip.lengthSec).toBe(0.25)
    moveClip(clip, 8)
    resizeClip(clip, 2)
    expect([clip.startSec, clip.lengthSec]).toEqual([8, 2])
  })
})
