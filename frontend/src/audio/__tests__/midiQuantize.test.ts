import { describe, expect, it } from 'vitest'
import { quantizeNotes, secondsToSteps } from '../midiQuantize'

describe('secondsToSteps', () => {
  it('converts at the project tempo', () => {
    // 120 BPM, 16 steps per bar: one beat is 0.5 s, so a step is 0.125 s.
    expect(secondsToSteps(1, 120, 16)).toBeCloseTo(8)
    expect(secondsToSteps(0.5, 120, 16)).toBeCloseTo(4)
    expect(secondsToSteps(1, 60, 16)).toBeCloseTo(4)
  })

  it('never returns a negative position', () => {
    expect(secondsToSteps(-1, 120, 16)).toBe(0)
  })
})

describe('quantizeNotes', () => {
  const note = { key: 60, start: 0.3, length: 0.6, velocity: 0.8 }

  it('snaps starts and lengths to the grid', () => {
    const [q] = quantizeNotes([note], 0.25)
    expect(q.start).toBe(0.25)
    expect(q.length).toBe(0.5)
  })

  it('keeps a note audible: the length never becomes zero', () => {
    const [q] = quantizeNotes([{ ...note, length: 0.01 }], 0.25)
    expect(q.length).toBe(0.25)
  })

  it('leaves notes alone when the snap is off', () => {
    expect(quantizeNotes([note], 0)[0]).toEqual(note)
  })

  it('does not mutate the input', () => {
    const before = { ...note }
    quantizeNotes([note], 0.25)
    expect(note).toEqual(before)
  })
})
