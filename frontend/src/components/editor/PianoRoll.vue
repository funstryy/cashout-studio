<script setup lang="ts">
/**
 * The piano roll.
 *
 * Attached to a channel, the way FL Studio does it: a channel is a sound,
 * and the roll is where you say what that sound plays. Drawing the first
 * note flips the channel from step mode to note mode, so the grid row above
 * stops being what sounds and becomes a summary of it - the two can never
 * both play.
 *
 * Pitch is resampling, not time-stretching. A note an octave up plays the
 * sample at double speed and is therefore shorter and snappier. That is what
 * a sampler does, and it is what makes a pitched 808 behave the way people
 * expect rather than sounding like a stretched vowel.
 *
 * Everything this roll draws is real: velocity scales the note's gain, pan
 * positions it, fine pitch detunes it, mute silences it, and all four are
 * read by the live scheduler and the offline bounce in channelRack.ts. There
 * are no controls here that do not reach the audio.
 */
import { computed, onBeforeUnmount, ref, watch } from 'vue'
import { useI18n } from 'vue-i18n'
import { MIDDLE_C, channelNotes } from '../../audio/timelineTypes'
import type { RackChannel, RackNote } from '../../audio/timelineTypes'
import { decodeMidi, encodeMidi } from '../../audio/midiFile'

const props = defineProps<{
  channel: RackChannel
  totalSteps: number
  stepsPerBar: number
  /** Where playback is, in steps, or null when stopped. */
  playhead: number | null
  /** Other channels of the same rack, drawn as ghost notes. */
  ghostChannels?: RackChannel[]
  /** Project tempo, for MIDI export. */
  bpm?: number
}>()

const emit = defineEmits<{ change: []; close: [] }>()
const { t } = useI18n()

// Six octaves: two below middle C covers a bassline, two above a lead, and
// the roll scrolls for anything beyond.
const LOW_KEY = 24
const HIGH_KEY = 96
const KEY_HEIGHT = 15
const LANE_HEIGHT = 64
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']

type Tool = 'draw' | 'select' | 'paint' | 'delete'
type LaneMode = 'velocity' | 'pan' | 'detune'

const stepWidth = ref(26)
const snap = ref(1)
const defaultLength = ref(1)
const tool = ref<Tool>('draw')
const laneMode = ref<LaneMode>('velocity')
const selected = ref<Set<string>>(new Set())
const marquee = ref<{ fromStep: number; fromKey: number; toStep: number; toKey: number } | null>(null)
const gridEl = ref<HTMLElement | null>(null)
const rollEl = ref<HTMLElement | null>(null)
const midiInput = ref<HTMLInputElement | null>(null)
/** Where a keyboard-played note goes when the transport is stopped. */
const entryStep = ref(0)
const keyboardOctave = ref(4)

const chordType = ref('off')
const snapToScale = ref(false)

const SCALES: Record<string, number[]> = {
  chromatic: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11],
  major: [0, 2, 4, 5, 7, 9, 11],
  minor: [0, 2, 3, 5, 7, 8, 10],
  harmonicMinor: [0, 2, 3, 5, 7, 8, 11],
  dorian: [0, 2, 3, 5, 7, 9, 10],
  mixolydian: [0, 2, 4, 5, 7, 9, 10],
  pentatonic: [0, 2, 4, 7, 9],
  blues: [0, 3, 5, 6, 7, 10],
}

const CHORDS: Record<string, number[]> = {
  off: [0],
  major: [0, 4, 7],
  minor: [0, 3, 7],
  dom7: [0, 4, 7, 10],
  maj7: [0, 4, 7, 11],
  min7: [0, 3, 7, 10],
  sus2: [0, 2, 7],
  sus4: [0, 5, 7],
  dim: [0, 3, 6],
}

const scaleRoot = computed({
  get: () => props.channel.scale?.root ?? 0,
  set: (value: number) => {
    props.channel.scale = { root: value, type: scaleType.value }
    emit('change')
  },
})
const scaleType = computed({
  get: () => props.channel.scale?.type ?? 'chromatic',
  set: (value: string) => {
    props.channel.scale = { root: scaleRoot.value, type: value }
    emit('change')
  },
})

const scalePitchClasses = computed(() => {
  const intervals = SCALES[scaleType.value] ?? SCALES.chromatic
  return new Set(intervals.map((interval) => (interval + scaleRoot.value) % 12))
})

function inScale(key: number): boolean {
  if (scaleType.value === 'chromatic') return true
  return scalePitchClasses.value.has(((key % 12) + 12) % 12)
}

function nearestInScale(key: number): number {
  if (!snapToScale.value || inScale(key)) return key
  for (let distance = 1; distance <= 12; distance++) {
    if (inScale(key - distance)) return key - distance
    if (inScale(key + distance)) return key + distance
  }
  return key
}

const keys = computed(() => {
  const list: number[] = []
  for (let key = HIGH_KEY; key >= LOW_KEY; key--) list.push(key)
  return list
})

function keyName(key: number): string {
  return `${NOTE_NAMES[((key % 12) + 12) % 12]}${Math.floor(key / 12) - 1}`
}
function isBlack(key: number): boolean {
  return [1, 3, 6, 8, 10].includes(((key % 12) + 12) % 12)
}
function keyTop(key: number): number {
  return (HIGH_KEY - key) * KEY_HEIGHT
}

const gridWidth = computed(() => props.totalSteps * stepWidth.value)
const gridHeight = computed(() => keys.value.length * KEY_HEIGHT)
const notes = computed(() => channelNotes(props.channel))
const channelColor = computed(() => props.channel.color ?? '#24e1c0')

const stepDivisions = computed(() => {
  const perBeat = Math.max(1, props.stepsPerBar / 4)
  const marks: { left: number; kind: 'bar' | 'beat' }[] = []
  for (let step = 0; step < props.totalSteps; step++) {
    if (step % props.stepsPerBar === 0) marks.push({ left: step * stepWidth.value, kind: 'bar' })
    else if (step % perBeat === 0) marks.push({ left: step * stepWidth.value, kind: 'beat' })
  }
  return marks
})

function noteStyle(note: RackNote) {
  return {
    left: `${note.start * stepWidth.value}px`,
    width: `${Math.max(4, note.length * stepWidth.value - 1)}px`,
    top: `${keyTop(note.key) + 1}px`,
    height: `${KEY_HEIGHT - 2}px`,
    background: note.muted
      ? 'repeating-linear-gradient(45deg, #2b3a4a 0 4px, #1a2430 4px 8px)'
      : channelColor.value,
    opacity: note.muted ? '0.8' : String(0.45 + 0.55 * note.velocity),
  }
}

function ghostStyle(note: RackNote, channel: RackChannel) {
  return {
    left: `${note.start * stepWidth.value}px`,
    width: `${Math.max(3, note.length * stepWidth.value - 1)}px`,
    top: `${keyTop(note.key) + 2}px`,
    height: `${KEY_HEIGHT - 4}px`,
    borderColor: channel.color ?? '#38bdf8',
  }
}

function ensureNotes(): RackNote[] {
  if (!props.channel.notes) props.channel.notes = []
  props.channel.mode = 'notes'
  return props.channel.notes
}

function clampKey(key: number): number {
  return Math.max(LOW_KEY, Math.min(HIGH_KEY, key))
}

function snapStep(steps: number): number {
  if (snap.value <= 0) return Math.max(0, steps)
  return Math.max(0, Math.round(steps / snap.value) * snap.value)
}

function minLength(): number {
  return snap.value > 0 ? snap.value : 0.25
}

function positionFrom(event: PointerEvent): { step: number; key: number } {
  const grid = gridEl.value
  if (!grid) return { step: 0, key: MIDDLE_C }
  const rect = grid.getBoundingClientRect()
  const step = (event.clientX - rect.left) / stepWidth.value
  const key = HIGH_KEY - Math.floor((event.clientY - rect.top) / KEY_HEIGHT)
  return { step: Math.max(0, step), key: clampKey(key) }
}

function selectOnly(id: string) {
  selected.value = new Set([id])
}
function toggleSelect(id: string) {
  const next = new Set(selected.value)
  if (next.has(id)) next.delete(id)
  else next.add(id)
  selected.value = next
}
function selectedNotes(): RackNote[] {
  return notes.value.filter((note) => selected.value.has(note.id))
}

// ─────────────────────────────── drags ───────────────────────────────

type Drag =
  | { kind: 'move'; originStep: number; originKey: number; items: { note: RackNote; start: number; key: number }[] }
  | { kind: 'resize'; originStep: number; items: { note: RackNote; length: number }[] }
  | { kind: 'paint'; lastStep: number }
  | { kind: 'lane'; lane: LaneMode }

let drag: Drag | null = null

function attach() {
  window.addEventListener('pointermove', onPointerMove)
  window.addEventListener('pointerup', onPointerUp, { once: true })
}

function detach() {
  window.removeEventListener('pointermove', onPointerMove)
}

function onPointerMove(event: PointerEvent) {
  if (!drag) return
  const { step, key } = positionFrom(event)

  if (drag.kind === 'move') {
    const rawDelta = step - drag.originStep
    const deltaStep = snap.value > 0 ? Math.round(rawDelta / snap.value) * snap.value : rawDelta
    const deltaKey = Math.round(key - drag.originKey)
    for (const item of drag.items) {
      item.note.start = Math.max(0, item.start + deltaStep)
      item.note.key = clampKey(nearestInScale(item.key + deltaKey))
    }
  } else if (drag.kind === 'resize') {
    const delta = step - drag.originStep
    const snapped = snap.value > 0 ? Math.round(delta / snap.value) * snap.value : delta
    for (const item of drag.items) item.note.length = Math.max(minLength(), item.length + snapped)
  } else if (drag.kind === 'paint') {
    if (Math.abs(step - drag.lastStep) < (snap.value || 0.25)) return
    drag.lastStep = step
    stampNote(snapStep(step), key, minLength())
  } else if (drag.kind === 'lane') {
    paintLane(event, drag.lane)
  }
}

function onPointerUp() {
  if (drag) {
    drag = null
    detach()
    emit('change')
  }
}

// ─────────────────────────────── editing ───────────────────────────────

function stampNote(start: number, key: number, length: number, velocity = 0.8): RackNote[] {
  const list = ensureNotes()
  const created: RackNote[] = []
  for (const interval of CHORDS[chordType.value] ?? [0]) {
    const note: RackNote = {
      id: crypto.randomUUID(),
      start: Math.max(0, start),
      length,
      key: clampKey(nearestInScale(key + interval)),
      velocity,
    }
    list.push(note)
    created.push(note)
  }
  selected.value = new Set(created.map((note) => note.id))
  return created
}

function onGridDown(event: PointerEvent) {
  if (event.button !== 0) return
  rollEl.value?.focus()
  const { step, key } = positionFrom(event)

  if (tool.value === 'select') {
    marquee.value = { fromStep: step, fromKey: key, toStep: step, toKey: key }
    drag = null
    window.addEventListener('pointermove', onMarqueeMove)
    window.addEventListener('pointerup', onMarqueeUp, { once: true })
    return
  }

  if (tool.value === 'paint') {
    stampNote(snapStep(step), key, minLength())
    drag = { kind: 'paint', lastStep: step }
    attach()
    return
  }

  const created = stampNote(snapStep(step), key, defaultLength.value)
  // Drag straight out of the click to set the length, like every roll does.
  drag = {
    kind: 'resize',
    originStep: step,
    items: created.map((note) => ({ note, length: note.length })),
  }
  attach()
}

function onMarqueeMove(event: PointerEvent) {
  if (!marquee.value) return
  const { step, key } = positionFrom(event)
  marquee.value = { ...marquee.value, toStep: step, toKey: key }
}

function onMarqueeUp() {
  window.removeEventListener('pointermove', onMarqueeMove)
  const box = marquee.value
  marquee.value = null
  if (!box) return
  const fromStep = Math.min(box.fromStep, box.toStep)
  const toStep = Math.max(box.fromStep, box.toStep)
  const lowKey = Math.min(box.fromKey, box.toKey)
  const highKey = Math.max(box.fromKey, box.toKey)
  const next = new Set<string>()
  for (const note of notes.value) {
    const overlaps = note.start < toStep && note.start + note.length > fromStep
    if (overlaps && note.key >= lowKey && note.key <= highKey) next.add(note.id)
  }
  selected.value = next
}

function onNoteDown(event: PointerEvent, note: RackNote) {
  if (event.button !== 0) return
  event.stopPropagation()

  if (tool.value === 'delete') {
    removeNote(note)
    return
  }

  if (event.shiftKey || event.ctrlKey || event.metaKey) {
    toggleSelect(note.id)
    return
  }
  if (!selected.value.has(note.id)) selectOnly(note.id)

  const targets = selectedNotes()
  const { step, key } = positionFrom(event)
  drag = {
    kind: 'move',
    originStep: step,
    originKey: key,
    items: (targets.length ? targets : [note]).map((item) => ({ note: item, start: item.start, key: item.key })),
  }
  attach()
}

function onResizeDown(event: PointerEvent, note: RackNote) {
  if (event.button !== 0) return
  event.stopPropagation()
  if (!selected.value.has(note.id)) selectOnly(note.id)
  const targets = selectedNotes()
  const { step } = positionFrom(event)
  drag = {
    kind: 'resize',
    originStep: step,
    items: (targets.length ? targets : [note]).map((item) => ({ note: item, length: item.length })),
  }
  attach()
}

function removeNote(note: RackNote) {
  const list = props.channel.notes
  if (!list) return
  const index = list.findIndex((item) => item.id === note.id)
  if (index !== -1) list.splice(index, 1)
  if (selected.value.has(note.id)) {
    const next = new Set(selected.value)
    next.delete(note.id)
    selected.value = next
  }
  emit('change')
}

function removeSelected() {
  const ids = selected.value
  if (!ids.size) return
  props.channel.notes = notes.value.filter((note) => !ids.has(note.id))
  selected.value = new Set()
  emit('change')
}

// ─────────────────────────────── clipboard & tools ───────────────────────────────

let clipboard: RackNote[] = []

function copySelection() {
  const picked = selectedNotes()
  if (picked.length) clipboard = picked.map((note) => ({ ...note }))
}

function pasteClipboard() {
  if (!clipboard.length) return
  const list = ensureNotes()
  const anchor = Math.min(...clipboard.map((note) => note.start))
  const target = Math.max(0, snapStep(props.playhead ?? anchor))
  const created: RackNote[] = []
  for (const source of clipboard) {
    const note: RackNote = {
      ...source,
      id: crypto.randomUUID(),
      start: target + (source.start - anchor),
    }
    list.push(note)
    created.push(note)
  }
  selected.value = new Set(created.map((note) => note.id))
  emit('change')
}

function cutSelection() {
  copySelection()
  removeSelected()
}

function duplicateSelection() {
  const picked = selectedNotes()
  if (!picked.length) return
  const list = ensureNotes()
  const span = Math.max(...picked.map((note) => note.start + note.length)) - Math.min(...picked.map((note) => note.start))
  const shift = Math.max(minLength(), span)
  const created: RackNote[] = []
  for (const source of picked) {
    const note: RackNote = { ...source, id: crypto.randomUUID(), start: source.start + shift }
    list.push(note)
    created.push(note)
  }
  selected.value = new Set(created.map((note) => note.id))
  emit('change')
}

function quantize() {
  const targets = selected.value.size ? selectedNotes() : notes.value
  if (!targets.length) return
  const grid = snap.value > 0 ? snap.value : 1
  for (const note of targets) {
    note.start = Math.max(0, Math.round(note.start / grid) * grid)
    note.length = Math.max(grid, Math.round(note.length / grid) * grid)
  }
  emit('change')
}

/** Turns a chord drawn flat into a rolled one, lowest note first. */
function strum() {
  const targets = selected.value.size ? selectedNotes() : notes.value
  if (!targets.length) return
  const groups = new Map<number, RackNote[]>()
  for (const note of targets) {
    const key = Math.round(note.start * 1000) / 1000
    const group = groups.get(key) ?? []
    group.push(note)
    groups.set(key, group)
  }
  const offset = Math.max(0.05, (snap.value || 0.25) / 4)
  for (const group of groups.values()) {
    group.sort((a, b) => a.key - b.key)
    group.forEach((note, index) => {
      note.start += index * offset
    })
  }
  emit('change')
}

/** Expands each chord into a rising/falling arpeggio over the chord's span. */
function arpeggiate() {
  const targets = selected.value.size ? selectedNotes() : notes.value
  if (!targets.length) return
  const list = ensureNotes()
  const groups = new Map<number, RackNote[]>()
  for (const note of targets) {
    const key = Math.round(note.start * 1000) / 1000
    const group = groups.get(key) ?? []
    group.push(note)
    groups.set(key, group)
  }
  const created: RackNote[] = []
  for (const [start, group] of groups) {
    if (group.length < 2) continue
    group.sort((a, b) => a.key - b.key)
    const span = Math.max(...group.map((note) => note.length))
    const slice = Math.max(minLength(), span / group.length)
    for (const note of group) {
      const index = list.indexOf(note)
      if (index !== -1) list.splice(index, 1)
    }
    group.forEach((note, index) => {
      const arp: RackNote = {
        ...note,
        id: crypto.randomUUID(),
        start: start + index * slice,
        length: slice,
      }
      list.push(arp)
      created.push(arp)
    })
  }
  selected.value = new Set(created.map((note) => note.id))
  emit('change')
}

function transpose(delta: number) {
  const targets = selected.value.size ? selectedNotes() : notes.value
  for (const note of targets) note.key = clampKey(note.key + delta)
  emit('change')
}

function toggleMuteSelected() {
  const targets = selected.value.size ? selectedNotes() : notes.value
  if (!targets.length) return
  const muted = !targets.every((note) => note.muted)
  for (const note of targets) note.muted = muted
  emit('change')
}

// ─────────────────────────────── lanes ───────────────────────────────

function laneValue(note: RackNote, lane: LaneMode): number {
  if (lane === 'velocity') return note.velocity
  if (lane === 'pan') return note.pan ?? 0
  return note.detune ?? 0
}

function laneBar(note: RackNote, lane: LaneMode) {
  const value = laneValue(note, lane)
  if (lane === 'velocity') {
    return { left: `${note.start * stepWidth.value + 1}px`, height: `${Math.max(2, value * LANE_HEIGHT)}px`, bottom: '0' }
  }
  const middle = LANE_HEIGHT / 2
  const offset = (value / (lane === 'pan' ? 1 : 100)) * middle
  return {
    left: `${note.start * stepWidth.value + 1}px`,
    height: `${Math.max(2, Math.abs(offset))}px`,
    top: `${offset >= 0 ? middle - offset : middle}px`,
  }
}

function laneBarClass(lane: LaneMode): string {
  if (lane === 'velocity') return 'bg-accent2'
  return lane === 'pan' ? 'bg-accent1' : 'bg-status-queued'
}

function startLane(event: PointerEvent, lane: LaneMode) {
  laneMode.value = lane
  drag = { kind: 'lane', lane }
  paintLane(event, lane)
  attach()
}

function paintLane(event: PointerEvent, lane: LaneMode): void {
  const laneEl = (event.currentTarget as HTMLElement | null)
  const target = laneEl?.getBoundingClientRect ? laneEl : document.querySelector('.pr-lane')?.getBoundingClientRect()
  if (!target) return
  const rect = target as DOMRect
  const x = event.clientX - rect.left
  const y = Math.max(0, Math.min(LANE_HEIGHT, event.clientY - rect.top))
  const value = 1 - y / LANE_HEIGHT
  const reach = stepWidth.value * 0.75
  for (const note of notes.value) {
    const noteX = note.start * stepWidth.value
    if (Math.abs(noteX - x) > reach && !(x >= noteX && x <= noteX + note.length * stepWidth.value)) continue
    if (lane === 'velocity') note.velocity = Math.max(0.05, value)
    else if (lane === 'pan') note.pan = Math.max(-1, Math.min(1, value * 2 - 1))
    else note.detune = Math.round((value * 2 - 1) * 100)
  }
}

// ─────────────────────────────── MIDI ───────────────────────────────

function stepsPerBeat(): number {
  return Math.max(1, props.stepsPerBar / 4)
}

function download(bytes: Uint8Array, name: string, mime: string): void {
  const copy = new Uint8Array(bytes)
  const blob = new Blob([copy.buffer as ArrayBuffer], { type: mime })
  const url = URL.createObjectURL(blob)
  const anchor = document.createElement('a')
  anchor.href = url
  anchor.download = name
  anchor.click()
  URL.revokeObjectURL(url)
}

function exportMidi(): void {
  const ticksPerBeat = 96
  const ticksPerStep = ticksPerBeat / stepsPerBeat()
  const bytes = encodeMidi({
    ticksPerBeat,
    bpm: props.bpm ?? 120,
    trackName: props.channel.name,
    notes: notes.value.map((note) => ({
      key: note.key,
      start: note.start * ticksPerStep,
      length: note.length * ticksPerStep,
      velocity: note.velocity,
    })),
  })
  download(bytes, `${props.channel.name || 'pattern'}.mid`, 'audio/midi')
}

async function onMidiFile(event: Event): Promise<void> {
  const input = event.target as HTMLInputElement
  const file = input.files?.[0]
  input.value = ''
  if (!file) return
  const decoded = decodeMidi(new Uint8Array(await file.arrayBuffer()))
  if (!decoded.notes.length) return
  const stepPerTick = stepsPerBeat() / decoded.ticksPerBeat
  const list = ensureNotes()
  const created: RackNote[] = []
  for (const note of decoded.notes) {
    const item: RackNote = {
      id: crypto.randomUUID(),
      start: Math.max(0, note.start * stepPerTick),
      length: Math.max(minLength(), note.length * stepPerTick),
      key: clampKey(note.key),
      velocity: note.velocity,
    }
    list.push(item)
    created.push(item)
  }
  selected.value = new Set(created.map((note) => note.id))
  emit('change')
}

// ─────────────────────────────── keys ───────────────────────────────

const NOTE_KEYS: Record<string, number> = {
  a: 0, w: 1, s: 2, e: 3, d: 4, f: 5, t: 6, g: 7, y: 8, h: 9, u: 10, j: 11, k: 12,
}

function onKeydown(event: KeyboardEvent): void {
  const modifier = event.ctrlKey || event.metaKey
  const typing = (event.target as HTMLElement | null)?.tagName
  if (typing === 'INPUT' || typing === 'SELECT' || typing === 'TEXTAREA') return

  if (modifier && event.key.toLowerCase() === 'a') {
    event.preventDefault()
    selected.value = new Set(notes.value.map((note) => note.id))
  } else if (modifier && event.key.toLowerCase() === 'c') {
    copySelection()
  } else if (modifier && event.key.toLowerCase() === 'x') {
    cutSelection()
  } else if (modifier && event.key.toLowerCase() === 'v') {
    pasteClipboard()
  } else if (modifier && event.key.toLowerCase() === 'b') {
    event.preventDefault()
    duplicateSelection()
  } else if (modifier && event.key.toLowerCase() === 'q') {
    event.preventDefault()
    quantize()
  } else if (event.key === 'Delete' || event.key === 'Backspace') {
    event.preventDefault()
    removeSelected()
  } else if (event.key === 'Escape') {
    selected.value = new Set()
  } else if (event.key === 'ArrowUp' || event.key === 'ArrowDown') {
    event.preventDefault()
    const octave = event.shiftKey ? 12 : 1
    transpose(event.key === 'ArrowUp' ? octave : -octave)
  } else if (event.key === 'ArrowLeft' || event.key === 'ArrowRight') {
    event.preventDefault()
    const move = (event.shiftKey ? props.stepsPerBar : snap.value || 1) * (event.key === 'ArrowRight' ? 1 : -1)
    for (const note of selectedNotes()) note.start = Math.max(0, note.start + move)
    emit('change')
  } else if (NOTE_KEYS[event.key.toLowerCase()] !== undefined) {
    // The PC keyboard as a piano, FL's layout: A-K is an octave, Z/X shift it.
    event.preventDefault()
    const start = snapStep(props.playhead ?? entryStep.value)
    stampNote(start, keyboardOctave.value * 12 + NOTE_KEYS[event.key.toLowerCase()], defaultLength.value)
    entryStep.value = start + (snap.value || defaultLength.value)
    emit('change')
  } else if (event.key.toLowerCase() === 'z' || event.key.toLowerCase() === 'x') {
    event.preventDefault()
    keyboardOctave.value = Math.max(0, Math.min(8, keyboardOctave.value + (event.key.toLowerCase() === 'x' ? 1 : -1)))
  }
}

function onWheel(event: WheelEvent): void {
  if (!event.ctrlKey && !event.metaKey) return
  event.preventDefault()
  stepWidth.value = Math.max(10, Math.min(80, stepWidth.value + (event.deltaY > 0 ? -3 : 3)))
}

/** A note channel's step row is a summary; the roll is the editor. */
function useSteps() {
  props.channel.mode = 'steps'
  emit('change')
}

function clearAll() {
  if (props.channel.notes) props.channel.notes = []
  props.channel.mode = 'steps'
  selected.value = new Set()
  emit('change')
}

watch(() => props.channel.id, () => {
  selected.value = new Set()
})

onBeforeUnmount(() => {
  detach()
  window.removeEventListener('pointermove', onMarqueeMove)
})
</script>

<template>
  <section ref="rollEl" class="card overflow-hidden" tabindex="0" @keydown="onKeydown" @wheel="onWheel">
    <header class="flex flex-wrap items-center gap-x-2 gap-y-1.5 border-b border-border px-3 py-1.5">
      <h3 class="text-sm font-semibold text-text">{{ t('pianoRoll.title') }}</h3>
      <span class="max-w-40 truncate text-xs" :style="{ color: channelColor }">{{ channel.name }}</span>

      <!-- Tools -->
      <div class="flex items-center gap-0.5 pl-1">
        <button
          v-for="item in [
            { id: 'draw', glyph: '✎', label: 'pianoRoll.toolDraw' },
            { id: 'select', glyph: '▭', label: 'pianoRoll.toolSelect' },
            { id: 'paint', glyph: '▦', label: 'pianoRoll.toolPaint' },
            { id: 'delete', glyph: '⌫', label: 'pianoRoll.toolDelete' },
          ]"
          :key="item.id"
          type="button"
          class="key h-6 w-6 text-[11px]"
          :class="tool === item.id ? 'key-on' : ''"
          :title="t(item.label)"
          @click="tool = item.id as Tool"
        >
          {{ item.glyph }}
        </button>
      </div>

      <label class="flex items-center gap-1 text-[11px] text-text-dim">
        {{ t('pianoRoll.snap') }}
        <select v-model.number="snap" class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[11px] text-text">
          <option :value="0">{{ t('pianoRoll.snapOff') }}</option>
          <option :value="0.25">1/4</option>
          <option :value="0.5">1/2</option>
          <option :value="1">1</option>
          <option :value="2">2</option>
          <option :value="4">4</option>
        </select>
      </label>

      <label class="flex items-center gap-1 text-[11px] text-text-dim">
        {{ t('pianoRoll.length') }}
        <input v-model.number="defaultLength" type="number" min="0.25" step="0.25" class="w-12 rounded border border-border bg-panel-2 px-1 py-0.5 text-[11px] text-text" />
      </label>

      <label class="flex items-center gap-1 text-[11px] text-text-dim">
        {{ t('pianoRoll.chord') }}
        <select v-model="chordType" class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[11px] text-text">
          <option value="off">{{ t('pianoRoll.chordOff') }}</option>
          <option value="major">maj</option>
          <option value="minor">min</option>
          <option value="dom7">7</option>
          <option value="maj7">maj7</option>
          <option value="min7">min7</option>
          <option value="sus2">sus2</option>
          <option value="sus4">sus4</option>
          <option value="dim">dim</option>
        </select>
      </label>

      <label class="flex items-center gap-1 text-[11px] text-text-dim">
        {{ t('pianoRoll.scaleRoot') }}
        <select
          :value="scaleRoot"
          class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[11px] text-text"
          @change="scaleRoot = Number(($event.target as HTMLSelectElement).value)"
        >
          <option v-for="(name, index) in NOTE_NAMES" :key="name" :value="index">{{ name }}</option>
        </select>
      </label>

      <label class="flex items-center gap-1 text-[11px] text-text-dim">
        <select
          :value="scaleType"
          class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[11px] text-text"
          @change="scaleType = ($event.target as HTMLSelectElement).value"
        >
          <option v-for="(_, id) in SCALES" :key="id" :value="id">{{ t(`pianoRoll.scale_${id}`) }}</option>
        </select>
        <input v-model="snapToScale" type="checkbox" :title="t('pianoRoll.snapToScale')" />
      </label>

      <label class="flex items-center gap-1 text-[11px] text-text-dim">
        {{ t('pianoRoll.zoom') }}
        <input v-model.number="stepWidth" type="range" min="10" max="80" step="2" class="w-20" />
      </label>

      <span class="text-[11px] text-text-faint">{{ t('pianoRoll.noteCount', { n: notes.length }) }}</span>

      <div class="ml-auto flex flex-wrap items-center gap-1">
        <button type="button" class="key h-6 px-2 text-[10px] uppercase tracking-wider" :title="t('pianoRoll.quantize')" @click="quantize">Q</button>
        <button type="button" class="key h-6 px-2 text-[10px] uppercase tracking-wider" :title="t('pianoRoll.duplicate')" @click="duplicateSelection">Dup</button>
        <button type="button" class="key h-6 px-2 text-[10px] uppercase tracking-wider" :title="t('pianoRoll.strum')" @click="strum">Strum</button>
        <button type="button" class="key h-6 px-2 text-[10px] uppercase tracking-wider" :title="t('pianoRoll.arpeggiate')" @click="arpeggiate">Arp</button>
        <button type="button" class="key h-6 px-2 text-[10px] uppercase tracking-wider" :title="t('pianoRoll.mute')" @click="toggleMuteSelected">Mute</button>
        <button type="button" class="key h-6 px-2 text-[10px] uppercase tracking-wider" :title="t('pianoRoll.midiExport')" @click="exportMidi">MIDI↓</button>
        <button type="button" class="key h-6 px-2 text-[10px] uppercase tracking-wider" :title="t('pianoRoll.midiImport')" @click="midiInput?.click()">MIDI↑</button>
        <input ref="midiInput" type="file" accept=".mid,.midi,audio/midi" class="hidden" @change="onMidiFile" />

        <button
          v-if="channel.mode === 'notes'"
          type="button"
          class="rounded border border-border px-2 py-1 text-[11px] text-text-dim hover:text-text"
          :title="t('pianoRoll.useStepsHint')"
          @click="useSteps"
        >
          {{ t('pianoRoll.useSteps') }}
        </button>
        <button type="button" class="rounded border border-border px-2 py-1 text-[11px] text-text-dim hover:text-status-failed" @click="clearAll">
          {{ t('pianoRoll.clear') }}
        </button>
        <button type="button" class="px-1 text-text-dim hover:text-text" @click="emit('close')">✕</button>
      </div>
    </header>

    <p v-if="channel.mode !== 'notes' && notes.length === 0" class="px-3 py-1.5 text-[11px] text-text-faint">
      {{ t('pianoRoll.emptyHint') }}
    </p>

    <div class="flex max-h-[34rem] overflow-auto">
      <!-- Keyboard -->
      <div class="sticky left-0 z-10 shrink-0 bg-panel">
        <div
          v-for="key in keys"
          :key="key"
          class="flex items-center justify-end border-b border-border/40 pr-1.5 text-[9px]"
          :class="isBlack(key) ? 'bg-panel-3 text-text-faint' : 'bg-panel-2 text-text-dim'"
          :style="{ height: `${KEY_HEIGHT}px`, width: '52px' }"
        >
          <span v-if="key % 12 === 0 || key === MIDDLE_C" :class="key === MIDDLE_C ? 'text-accent1' : ''">
            {{ keyName(key) }}
          </span>
        </div>
      </div>

      <div>
        <!-- Grid -->
        <div
          ref="gridEl"
          class="pr-grid relative cursor-crosshair select-none"
          :style="{ width: `${gridWidth}px`, height: `${gridHeight}px` }"
          @pointerdown="onGridDown"
        >
          <!-- Rows: black keys shaded, scale tones tinted -->
          <div
            v-for="(key, row) in keys"
            :key="`row-${key}`"
            class="absolute left-0 w-full border-b border-border/25"
            :class="isBlack(key) ? 'bg-panel-2/40' : ''"
            :style="{
              top: `${row * KEY_HEIGHT}px`,
              height: `${KEY_HEIGHT}px`,
              background: inScale(key) && scaleType !== 'chromatic'
                ? (key % 12 === scaleRoot % 12 ? 'rgba(36,225,192,0.10)' : 'rgba(36,225,192,0.035)')
                : undefined,
            }"
          ></div>

          <!-- Bar and beat lines -->
          <div
            v-for="(mark, index) in stepDivisions"
            :key="`col-${index}`"
            class="pointer-events-none absolute top-0 h-full"
            :class="mark.kind === 'bar' ? 'border-l border-border-strong' : 'border-l border-border/60'"
            :style="{ left: `${mark.left}px` }"
          ></div>

          <!-- Ghost notes from the other channels -->
          <template v-for="ghost in ghostChannels ?? []" :key="`ghost-${ghost.id}`">
            <div
              v-for="note in channelNotes(ghost).filter((n) => !n.muted)"
              :key="`ghost-${ghost.id}-${note.id}`"
              class="pointer-events-none absolute rounded-[2px] border bg-transparent opacity-25"
              :style="ghostStyle(note, ghost)"
            ></div>
          </template>

          <!-- Playhead -->
          <div
            v-if="playhead != null"
            class="pointer-events-none absolute top-0 z-20 h-full w-px bg-accent1"
            :style="{ left: `${playhead * stepWidth}px` }"
          ></div>

          <!-- Notes -->
          <div
            v-for="note in notes"
            :key="note.id"
            class="absolute z-10 overflow-hidden rounded-[2px] border border-black/40 shadow-[0_1px_2px_rgba(0,0,0,0.5)]"
            :class="selected.has(note.id) ? 'ring-1 ring-inset ring-white' : ''"
            :style="noteStyle(note)"
            :title="`${keyName(note.key)} · ${t('pianoRoll.velocity', { n: Math.round(note.velocity * 100) })}`"
            @pointerdown="onNoteDown($event, note)"
            @contextmenu.prevent="removeNote(note)"
          >
            <span v-if="note.length * stepWidth > 26" class="pointer-events-none absolute left-1 top-0 text-[8px] leading-[13px] text-black/70">
              {{ keyName(note.key) }}
            </span>
            <!-- Resize handle -->
            <span
              class="absolute right-0 top-0 h-full w-1.5 cursor-ew-resize bg-white/25"
              @pointerdown.stop="onResizeDown($event, note)"
            ></span>
          </div>

          <!-- Marquee -->
          <div
            v-if="marquee"
            class="pointer-events-none absolute z-20 border border-accent1/70 bg-accent1/10"
            :style="{
              left: `${Math.min(marquee.fromStep, marquee.toStep) * stepWidth}px`,
              top: `${keyTop(Math.max(marquee.fromKey, marquee.toKey))}px`,
              width: `${Math.abs(marquee.toStep - marquee.fromStep) * stepWidth}px`,
              height: `${(Math.abs(marquee.toKey - marquee.fromKey) + 1) * KEY_HEIGHT}px`,
            }"
          ></div>
        </div>

        <!-- Parameter lane -->
        <div
          class="pr-lane relative cursor-ns-resize border-t border-border bg-panel-2/50"
          :style="{ width: `${gridWidth}px`, height: `${LANE_HEIGHT}px` }"
          @pointerdown.prevent="startLane($event, laneMode)"
        >
          <div v-if="laneMode !== 'velocity'" class="pointer-events-none absolute inset-x-0 top-1/2 border-t border-border/60"></div>
          <div
            v-for="note in notes"
            :key="`lane-${note.id}`"
            class="absolute w-1.5 rounded-t"
            :class="[laneBarClass(laneMode), selected.has(note.id) ? 'ring-1 ring-white/60' : '']"
            :style="laneBar(note, laneMode)"
          ></div>
          <div class="absolute left-1 top-1 flex gap-1">
            <button
              v-for="lane in [
                { id: 'velocity', label: 'pianoRoll.velocityLane' },
                { id: 'pan', label: 'pianoRoll.panLane' },
                { id: 'detune', label: 'pianoRoll.pitchLane' },
              ]"
              :key="lane.id"
              type="button"
              class="key px-1.5 py-0.5 text-[9px] uppercase tracking-wider"
              :class="laneMode === lane.id ? 'key-on' : ''"
              @pointerdown.stop
              @click.stop="laneMode = lane.id as LaneMode"
            >
              {{ t(lane.label) }}
            </button>
          </div>
        </div>
      </div>
    </div>
  </section>
</template>
