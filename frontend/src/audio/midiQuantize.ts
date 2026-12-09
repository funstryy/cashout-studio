/**
 * Turning the engine's recorded MIDI (seconds) into pattern notes (steps).
 *
 * Pure, so the timing conversion and quantization are testable exactly.
 */
import type { RecordedNote } from '../api/nativeMidi'

/** Steps per second at a tempo: a bar is four beats and `stepsPerBar` steps. */
export function secondsToSteps(seconds: number, bpm: number, stepsPerBar: number): number {
  const safeBpm = Math.max(1, bpm)
  return Math.max(0, seconds) * (stepsPerBar / 4) * (safeBpm / 60)
}

/**
 * Snaps starts and lengths to the grid. A length never becomes zero: a note
 * with no length cannot be grabbed again in the roll.
 */
export function quantizeNotes(notes: RecordedNote[], snap: number): RecordedNote[] {
  if (snap <= 0) return notes.map((note) => ({ ...note }))
  return notes.map((note) => ({
    ...note,
    start: Math.max(0, Math.round(note.start / snap) * snap),
    length: Math.max(snap, Math.round(note.length / snap) * snap),
  }))
}
