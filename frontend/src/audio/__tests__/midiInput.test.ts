import { describe, expect, it } from 'vitest'
import { MidiRecorder, parseMidiMessage } from '../midiInput'

describe('parseMidiMessage', () => {
  it('reads note on with velocity', () => {
    const event = parseMidiMessage(new Uint8Array([0x90, 60, 127]))
    expect(event).toEqual({ type: 'noteOn', channel: 0, note: 60, velocity: 1 })
  })

  it('treats note-on with velocity 0 as note-off', () => {
    expect(parseMidiMessage(new Uint8Array([0x90, 60, 0]))?.type).toBe('noteOff')
    expect(parseMidiMessage(new Uint8Array([0x80, 60, 40]))?.type).toBe('noteOff')
  })

  it('keeps the channel', () => {
    expect(parseMidiMessage(new Uint8Array([0x95, 60, 100]))?.channel).toBe(5)
  })

  it('reads pitch bend around the centre', () => {
    expect(parseMidiMessage(new Uint8Array([0xe0, 0x00, 0x40]))?.value).toBeCloseTo(0)
    expect(parseMidiMessage(new Uint8Array([0xe0, 0x7f, 0x7f]))?.value).toBeGreaterThan(0.99)
  })

  it('reads CC and ignores clock', () => {
    expect(parseMidiMessage(new Uint8Array([0xb0, 64, 127]))).toMatchObject({ type: 'cc', controller: 64 })
    expect(parseMidiMessage(new Uint8Array([0xf8]))).toBeNull()
  })
})

describe('MidiRecorder', () => {
  it('records a note with its real duration and velocity', () => {
    const recorder = new MidiRecorder(0.25)
    recorder.noteOn(60, 0.8, 0.1)
    recorder.noteOff(60, 1.1)
    const notes = recorder.take()
    expect(notes).toHaveLength(1)
    expect(notes[0]).toMatchObject({ start: 0, key: 60, velocity: 0.8 })
    expect(notes[0].length).toBeCloseTo(1.0)
  })

  it('quantizes to the snap grid', () => {
    const recorder = new MidiRecorder(0.5)
    recorder.noteOn(60, 1, 0.3)
    recorder.noteOff(60, 0.9)
    const [note] = recorder.take()
    expect(note.start).toBe(0.5)
    expect(note.length).toBe(0.5)
  })

  it('a repeated note-on closes the previous note', () => {
    const recorder = new MidiRecorder(0.25)
    recorder.noteOn(60, 1, 0)
    recorder.noteOn(60, 1, 1)
    recorder.noteOff(60, 2)
    expect(recorder.take().map((n) => n.start)).toEqual([0, 1])
  })

  it('sustain holds the note until the pedal is released', () => {
    const recorder = new MidiRecorder(0.25)
    recorder.setSustain(true, 0)
    recorder.noteOn(64, 1, 0)
    recorder.noteOff(64, 1)
    expect(recorder.notes).toHaveLength(0)
    recorder.setSustain(false, 3)
    const [note] = recorder.take()
    expect(note.key).toBe(64)
    expect(note.length).toBeCloseTo(3)
  })

  it('allNotesOff never leaves a note held (stop / disconnect)', () => {
    const recorder = new MidiRecorder(0.25)
    recorder.noteOn(60, 1, 0)
    recorder.noteOn(62, 1, 0.5)
    recorder.allNotesOff(2)
    const notes = recorder.take()
    expect(notes.map((n) => n.key).sort()).toEqual([60, 62])
    expect(notes.every((n) => n.length > 0)).toBe(true)
  })

  it('take() starts a fresh recording', () => {
    const recorder = new MidiRecorder()
    recorder.noteOn(60, 1, 0)
    recorder.noteOff(60, 1)
    expect(recorder.take()).toHaveLength(1)
    expect(recorder.take()).toHaveLength(0)
  })
})
