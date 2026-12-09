/**
 * MIDI input: message parsing and note recording.
 *
 * Pure logic, no browser objects, so it is testable without a device. The
 * device layer (`useMidiInput`) only feeds these functions bytes and a
 * transport position.
 */

export type MidiEventType = 'noteOn' | 'noteOff' | 'pitchBend' | 'cc' | 'aftertouch'

export interface MidiEvent {
  type: MidiEventType
  /** 0..15 */
  channel: number
  note?: number
  /** 0..1 */
  velocity?: number
  controller?: number
  /** 0..1 for CC, -1..1 for pitch bend */
  value?: number
}

export interface RecordedMidiNote {
  id: string
  /** In steps, on the pattern grid. */
  start: number
  length: number
  key: number
  velocity: number
}

const SUSTAIN = 64

/** Decodes one MIDI message. Returns null for clock, sysex and anything else
 *  the DAW does not act on. */
export function parseMidiMessage(data: Uint8Array | ArrayLike<number>): MidiEvent | null {
  if (!data || data.length < 2) return null
  const status = data[0] & 0xf0
  const channel = data[0] & 0x0f
  const first = data[1] & 0x7f
  const second = data.length > 2 ? data[2] & 0x7f : 0

  if (status === 0x90) {
    // Note-on with velocity 0 is the note-off convention every keyboard uses.
    if (second === 0) return { type: 'noteOff', channel, note: first, velocity: 0 }
    return { type: 'noteOn', channel, note: first, velocity: second / 127 }
  }
  if (status === 0x80) return { type: 'noteOff', channel, note: first, velocity: second / 127 }
  if (status === 0xe0) {
    const raw = (second << 7) | first // 14-bit, 8192 = centre
    return { type: 'pitchBend', channel, value: (raw - 8192) / 8192 }
  }
  if (status === 0xb0) return { type: 'cc', channel, controller: first, value: second / 127 }
  if (status === 0xd0) return { type: 'aftertouch', channel, value: first / 127 }
  return null
}

/**
 * A MIDI recorder for one pattern.
 *
 * Turns note-on/note-off pairs into notes with a real duration, honours the
 * sustain pedal, and can always produce a clean state: `allNotesOff` is what
 * a stop, a device unplug or an instrument switch calls, so a note can never
 * be left held forever.
 */
export class MidiRecorder {
  /** Snap in steps; 0 records exactly where the note was played. */
  snap: number
  notes: RecordedMidiNote[] = []

  private held = new Map<number, { start: number; velocity: number }>()
  private sustained = new Set<number>()
  private sustainDown = false

  constructor(snap = 0.25) {
    this.snap = snap
  }

  private quantize(step: number): number {
    const value = Math.max(0, step)
    if (this.snap <= 0) return value
    return Math.round(value / this.snap) * this.snap
  }

  noteOn(note: number, velocity: number, step: number): void {
    if (velocity <= 0) {
      this.noteOff(note, step)
      return
    }
    // A second note-on for the same key closes the first: keyboards repeat
    // before the off arrives, and two notes with one off would leak one.
    if (this.held.has(note)) this.noteOff(note, step)
    this.held.set(note, { start: this.quantize(step), velocity: Math.max(0.05, Math.min(1, velocity)) })
  }

  noteOff(note: number, step: number): void {
    const entry = this.held.get(note)
    if (!entry) return
    if (this.sustainDown) {
      this.sustained.add(note)
      return
    }
    this.close(note, entry, step)
  }

  setSustain(down: boolean, step: number): void {
    this.sustainDown = down
    if (down) return
    for (const note of [...this.sustained]) {
      const entry = this.held.get(note)
      if (entry) this.close(note, entry, step)
    }
    this.sustained.clear()
  }

  /** Closes every held note - stop, disconnect, instrument change. */
  allNotesOff(step: number): void {
    for (const [note, entry] of [...this.held]) this.close(note, entry, step)
    this.sustained.clear()
    this.sustainDown = false
  }

  private close(note: number, entry: { start: number; velocity: number }, step: number): void {
    this.held.delete(note)
    this.sustained.delete(note)
    const end = this.quantize(step)
    const minimum = this.snap > 0 ? this.snap : 0.25
    const length = Math.max(minimum, end - entry.start)
    this.notes.push({
      id: crypto.randomUUID(),
      start: entry.start,
      length,
      key: note,
      velocity: entry.velocity,
    })
  }

  /** Returns what was recorded and starts a fresh take. */
  take(): RecordedMidiNote[] {
    const recorded = this.notes
    this.notes = []
    return recorded
  }
}

export const MIDI_SUSTAIN_CONTROLLER = SUSTAIN
