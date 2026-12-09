import { describe, expect, it } from 'vitest'
import { decodeMidi, encodeMidi } from '../midiFile'

describe('midiFile', () => {
  it('round-trips notes through encode and decode', () => {
    const bytes = encodeMidi({
      ticksPerBeat: 96,
      bpm: 120,
      notes: [
        { key: 60, start: 0, length: 96, velocity: 1 },
        { key: 64, start: 96, length: 48, velocity: 0.5 },
        { key: 67, start: 192, length: 24, velocity: 0.25 },
      ],
    })
    const decoded = decodeMidi(bytes)
    expect(decoded.ticksPerBeat).toBe(96)
    expect(decoded.tempoBpm).toBeCloseTo(120, 2)
    expect(decoded.notes).toHaveLength(3)
    expect(decoded.notes.map((n) => n.key)).toEqual([60, 64, 67])
    expect(decoded.notes.map((n) => n.start)).toEqual([0, 96, 192])
    expect(decoded.notes.map((n) => n.length)).toEqual([96, 48, 24])
    expect(decoded.notes[1].velocity).toBeCloseTo(0.5, 1)
  })

  it('keeps a zero-length overlap from stacking a note on itself', () => {
    const bytes = encodeMidi({
      ticksPerBeat: 96,
      bpm: 90,
      notes: [
        { key: 60, start: 0, length: 96, velocity: 0.8 },
        { key: 60, start: 96, length: 96, velocity: 0.8 },
      ],
    })
    const decoded = decodeMidi(bytes)
    expect(decoded.notes).toHaveLength(2)
    expect(decoded.notes[1].start).toBe(96)
  })

  it('returns nothing for bytes that are not a MIDI file', () => {
    expect(decodeMidi(new Uint8Array([1, 2, 3])).notes).toEqual([])
    expect(decodeMidi(new Uint8Array(0)).notes).toEqual([])
  })
})
