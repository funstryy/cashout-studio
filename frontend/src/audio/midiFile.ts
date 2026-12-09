/**
 * Standard MIDI File (SMF) reading and writing for the piano roll.
 *
 * Deliberately dependency-free and pure: bytes in, notes out. The roll owns
 * the note model; this file only knows about ticks, tempo and the SMF chunk
 * layout, so it can be tested without a browser or an audio context.
 *
 * Supported on the way in: format 0 and 1, running status, note on/off pairs
 * (including note-on with velocity 0), tempo meta events. Everything else is
 * skipped by length, which is what makes the parser tolerate the many meta and
 * sysex events real files carry.
 *
 * On the way out: a format 0 file, one track, one tempo event, notes sorted by
 * tick with note-offs before note-ons so zero-length overlaps never stack.
 */

export interface MidiFileNote {
  /** MIDI note number, 0..127. */
  key: number
  /** Start, in ticks from the top of the file. */
  start: number
  /** Length, in ticks. */
  length: number
  /** 0..1, scaled from the file's 1..127. */
  velocity: number
}

export interface DecodedMidi {
  notes: MidiFileNote[]
  /** Ticks per quarter note, from the header. */
  ticksPerBeat: number
  /** First tempo event, in BPM, when the file has one. */
  tempoBpm: number | null
}

const NOTE_ON = 0x90
const NOTE_OFF = 0x80

function readU16(bytes: Uint8Array, at: number): number {
  return (bytes[at] << 8) | bytes[at + 1]
}

function readU32(bytes: Uint8Array, at: number): number {
  return ((bytes[at] << 24) | (bytes[at + 1] << 16) | (bytes[at + 2] << 8) | bytes[at + 3]) >>> 0
}

function ascii(bytes: Uint8Array, at: number, length: number): string {
  let text = ''
  for (let i = 0; i < length; i++) text += String.fromCharCode(bytes[at + i])
  return text
}

/** Variable-length quantity: 7 bits per byte, high bit means "continues". */
function readVarLen(bytes: Uint8Array, at: number): { value: number; next: number } {
  let value = 0
  let index = at
  for (;;) {
    const byte = bytes[index++]
    value = (value << 7) | (byte & 0x7f)
    if ((byte & 0x80) === 0) break
    if (index >= bytes.length) break
  }
  return { value, next: index }
}

export function decodeMidi(bytes: Uint8Array): DecodedMidi {
  const empty: DecodedMidi = { notes: [], ticksPerBeat: 480, tempoBpm: null }
  if (bytes.length < 14 || ascii(bytes, 0, 4) !== 'MThd') return empty

  const ticksPerBeat = readU16(bytes, 12) || 480
  const trackCount = readU16(bytes, 10)
  const notes: MidiFileNote[] = []
  // Open note-ons, per (track, channel, key): a note ends at the matching off.
  const open = new Map<string, { start: number; velocity: number }>()
  let tempoBpm: number | null = null
  let offset = 8 + readU32(bytes, 4)

  for (let track = 0; track < trackCount && offset + 8 <= bytes.length; track++) {
    if (ascii(bytes, offset, 4) !== 'MTrk') break
    const length = readU32(bytes, offset + 4)
    const end = Math.min(bytes.length, offset + 8 + length)
    let index = offset + 8
    let tick = 0
    let running = 0

    while (index < end) {
      const delta = readVarLen(bytes, index)
      tick += delta.value
      index = delta.next
      if (index >= end) break

      let status = bytes[index]
      if (status & 0x80) {
        index++
        if (status < 0xf0) running = status
      } else {
        // Running status: the byte is the first data byte of the last event.
        status = running
      }

      if (status === 0xff) {
        const type = bytes[index++]
        const meta = readVarLen(bytes, index)
        index = meta.next
        if (type === 0x51 && meta.value >= 3) {
          const micros = (bytes[index] << 16) | (bytes[index + 1] << 8) | bytes[index + 2]
          if (micros > 0 && tempoBpm === null) tempoBpm = Math.round((60_000_000 / micros) * 100) / 100
        }
        index += meta.value
        continue
      }
      if (status === 0xf0 || status === 0xf7) {
        const sysex = readVarLen(bytes, index)
        index = sysex.next + sysex.value
        continue
      }

      const kind = status & 0xf0
      const channel = status & 0x0f
      const data1 = bytes[index]
      const data2 = bytes[index + 1]
      index += 2

      if (kind === NOTE_ON && data2 > 0) {
        open.set(`${track}:${channel}:${data1}`, { start: tick, velocity: data2 })
      } else if (kind === NOTE_OFF || (kind === NOTE_ON && data2 === 0)) {
        const id = `${track}:${channel}:${data1}`
        const started = open.get(id)
        if (!started) continue
        open.delete(id)
        const length = Math.max(1, tick - started.start)
        notes.push({
          key: data1,
          start: started.start,
          length,
          velocity: Math.max(0.05, Math.min(1, started.velocity / 127)),
        })
      } else if (kind === 0xc0 || kind === 0xd0) {
        index -= 1 // program change and channel pressure carry one byte
      }
    }
    offset = end
  }

  notes.sort((a, b) => a.start - b.start || a.key - b.key)
  return { notes, ticksPerBeat, tempoBpm }
}

function writeVarLen(value: number): number[] {
  const out = [value & 0x7f]
  let rest = value >>> 7
  while (rest > 0) {
    out.unshift((rest & 0x7f) | 0x80)
    rest >>>= 7
  }
  return out
}

function writeU16(value: number): number[] {
  return [(value >> 8) & 0xff, value & 0xff]
}

function writeU32(value: number): number[] {
  return [(value >>> 24) & 0xff, (value >>> 16) & 0xff, (value >>> 8) & 0xff, value & 0xff]
}

/**
 * Encodes notes to a format 0 file.
 *
 * `notes` are already in ticks, so the caller converts from the roll's step
 * grid with its own resolution - this module never guesses what a step is.
 */
export function encodeMidi(options: {
  notes: MidiFileNote[]
  ticksPerBeat: number
  bpm: number
  trackName?: string
}): Uint8Array {
  const { notes, ticksPerBeat, bpm } = options
  const events: { tick: number; order: number; bytes: number[] }[] = []

  const micros = Math.max(1, Math.round(60_000_000 / Math.max(1, bpm)))
  events.push({
    tick: 0,
    order: 0,
    bytes: [0xff, 0x51, 0x03, (micros >> 16) & 0xff, (micros >> 8) & 0xff, micros & 0xff],
  })
  if (options.trackName) {
    const name = Array.from(options.trackName.slice(0, 64)).map((c) => c.charCodeAt(0) & 0x7f)
    events.push({ tick: 0, order: 0, bytes: [0xff, 0x03, ...writeVarLen(name.length), ...name] })
  }

  for (const note of notes) {
    const key = Math.max(0, Math.min(127, Math.round(note.key)))
    const velocity = Math.max(1, Math.min(127, Math.round(note.velocity * 127)))
    const start = Math.max(0, Math.round(note.start))
    const end = start + Math.max(1, Math.round(note.length))
    // Note-off sorts first at the same tick (order 1 vs 2), so a note that
    // starts exactly where another ends releases before it retriggers.
    events.push({ tick: start, order: 2, bytes: [NOTE_ON, key, velocity] })
    events.push({ tick: end, order: 1, bytes: [NOTE_OFF, key, 0] })
  }

  events.sort((a, b) => a.tick - b.tick || a.order - b.order)

  const track: number[] = []
  let previous = 0
  for (const event of events) {
    track.push(...writeVarLen(event.tick - previous), ...event.bytes)
    previous = event.tick
  }
  track.push(0x00, 0xff, 0x2f, 0x00) // end of track

  return new Uint8Array([
    ...Array.from('MThd').map((c) => c.charCodeAt(0)),
    ...writeU32(6),
    ...writeU16(0), // format 0
    ...writeU16(1), // one track
    ...writeU16(ticksPerBeat),
    ...Array.from('MTrk').map((c) => c.charCodeAt(0)),
    ...writeU32(track.length),
    ...track,
  ])
}
