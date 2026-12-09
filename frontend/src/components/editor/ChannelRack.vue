<script setup lang="ts">
/**
 * The channel rack.
 *
 * One row per sample, one square per step. It plays on its own loop, at the
 * project's tempo, independently of the timeline transport - a pattern is
 * something you build while the arrangement sits still, and stopping the
 * whole song to audition a hi-hat is what makes people stop using a rack.
 *
 * Bouncing is what connects the two: the pattern renders through the same
 * graph it was heard through and lands on the timeline as an ordinary clip.
 */
import { computed, onBeforeUnmount, ref, watch } from 'vue'
import { useI18n } from 'vue-i18n'
import {
  BAR_CHOICES,
  STEPS_PER_BAR_CHOICES,
  activatePattern,
  addPattern,
  capturePattern,
  cyclePatternColor,
  duplicatePattern,
  ensurePatterns,
  rackTotalSteps,
  removePattern,
  renamePattern,
  resizeChannelSteps,
  startRack,
} from '../../audio/channelRack'
import { channelMode, channelNotes } from '../../audio/timelineTypes'
import { useNativeMidi } from '../../composables/useNativeMidi'
import { quantizeNotes, secondsToSteps } from '../../audio/midiQuantize'
import PianoRoll from './PianoRoll.vue'
import InstrumentPanel from './InstrumentPanel.vue'
import type { RackHandle } from '../../audio/channelRack'
import type { ChannelRack, RackChannel } from '../../audio/timelineTypes'
import type { MasterSettings } from '../../audio/mixerEngine'
import { getSharedAudioCtx } from '../../composables/audioPlayback'
import LibraryPicker from './LibraryPicker.vue'

const props = defineProps<{
  rack: ChannelRack
  master: MasterSettings
  buffers: Map<string, AudioBuffer>
  bpm: number
  bouncing?: boolean
  /** Whether the native engine is installed: the native render needs it. */
  nativeAvailable?: boolean
}>()

const emit = defineEmits<{
  /** A sample was chosen; the page decodes it before the channel appears. */
  addChannel: [payload: { sourceUrl: string; sourceLabel: string }]
  change: []
  bounce: [repeats: number]
  /** Render the pattern through the native engine instead of Web Audio. */
  bounceNative: [repeats: number]
  openPlugins: [channelId: string]
}>()

const { t } = useI18n()

const playing = ref(false)
const currentStep = ref(-1)
const pickerOpen = ref(false)
const repeats = ref(1)
let handle: RackHandle | null = null

// Patterns belong to the rack document. An old project (or a new rack) gets
// one the first time it is opened, capturing what is already programmed.
ensurePatterns(props.rack)

const activePattern = computed(
  () => props.rack.patterns?.find((pattern) => pattern.id === props.rack.activePatternId) ?? null,
)

/**
 * Every edit goes through here.
 *
 * The active pattern is the live channel data, so it is captured on each
 * change: saving, bouncing or switching patterns then never loses the last
 * few clicks.
 */
function changed() {
  capturePattern(props.rack)
  emit('change')
}

function choosePattern(id: string) {
  if (id === props.rack.activePatternId) return
  activatePattern(props.rack, id)
  emit('change')
}

function onAddPattern() {
  addPattern(props.rack)
  emit('change')
}

function onDuplicatePattern() {
  duplicatePattern(props.rack)
  emit('change')
}

function onRemovePattern() {
  const id = props.rack.activePatternId
  if (!id) return
  removePattern(props.rack, id)
  emit('change')
}

function onRenamePattern(event: Event) {
  const id = props.rack.activePatternId
  if (!id) return
  renamePattern(props.rack, id, (event.target as HTMLInputElement).value)
  emit('change')
}

function onPatternColor() {
  const id = props.rack.activePatternId
  if (!id) return
  cyclePatternColor(props.rack, id)
  emit('change')
}

// ── MIDI input (native) ──
//
// The engine (WinMM) owns the device; this only drives it through Cashout's
// backend. Recorded notes arrive on the project clock and are converted to
// steps here.
const {
  devices: midiDevices,
  selected: midiSelected,
  status: midiStatus,
  recording: midiRecording,
  monitor: midiMonitor,
  refreshDevices: refreshMidiDevices,
  openDevice: openMidiDevice,
  route: routeMidi,
  setMonitor: setMidiMonitor,
  startRecording: startMidiRecording,
  stopRecording: stopMidiRecording,
  panic: midiPanic,
} = useNativeMidi()

async function ensureMidi(): Promise<boolean> {
  if (midiStatus.value?.open) return true
  await refreshMidiDevices()
  if (midiSelected.value < 0) return false
  await openMidiDevice()
  return Boolean(midiStatus.value?.open)
}

function onMidiDevice(event: Event): void {
  midiSelected.value = Number((event.target as HTMLSelectElement).value)
}

async function toggleMidiRecord(): Promise<void> {
  if (midiRecording.value) {
    await finishMidiRecording()
    return
  }
  const target = rollChannel.value ?? props.rack.channels[0]
  if (!target) return
  if (!(await ensureMidi())) return
  if (!rollChannel.value) openRoll(target.id)
  await routeMidi(props.rack.channels.indexOf(target))
  await startMidiRecording()
  if (!playing.value) play()
}

async function finishMidiRecording(): Promise<void> {
  const recorded = await stopMidiRecording()
  const target = rollChannel.value ?? props.rack.channels[0]
  if (!target || !recorded.length) return
  const notes = quantizeNotes(
    recorded.map((note) => ({
      ...note,
      start: secondsToSteps(note.start, props.bpm, props.rack.stepsPerBar),
      length: secondsToSteps(note.length, props.bpm, props.rack.stepsPerBar),
    })),
    0.25,
  )
  if (!target.notes) target.notes = []
  target.mode = 'notes'
  for (const note of notes) {
    target.notes.push({
      id: crypto.randomUUID(),
      start: note.start,
      length: note.length,
      key: note.key,
      velocity: note.velocity,
    })
  }
  changed()
}

async function onMidiPanic(): Promise<void> {
  await midiPanic()
}

const totalSteps = computed(() => rackTotalSteps(props.rack))
const stepIndexes = computed(() => Array.from({ length: totalSteps.value }, (_, i) => i))

/** Every fourth square starts a beat, which is what makes a grid readable. */
function isBeatStart(index: number): boolean {
  return index % (props.rack.stepsPerBar / 4) === 0
}

function isBarStart(index: number): boolean {
  return index % props.rack.stepsPerBar === 0
}

function stop() {
  void midiPanic()
  handle?.stop()
  handle = null
  playing.value = false
  currentStep.value = -1
}

function play() {
  if (playing.value) {
    stop()
    return
  }
  if (!props.rack.channels.length) return
  handle = startRack({
    ctx: getSharedAudioCtx(),
    rack: props.rack,
    master: props.master,
    buffers: props.buffers,
    bpm: props.bpm,
    onStep: (step) => (currentStep.value = step),
  })
  playing.value = true
}

function toggleStep(channel: RackChannel, index: number) {
  channel.steps[index] = !channel.steps[index]
  changed()
}

/** Drag across a row to paint several steps at once, as a rack should. */
const painting = ref<boolean | null>(null)

/** Which channel's roll is open, if any. One at a time: two rolls side by
 *  side is a window manager, not a sequencer. */
const rollChannelId = ref<string | null>(null)

/**
 * Opened from the toolbar rather than from a channel's own button.
 *
 * FL's F7 opens the piano roll for whatever channel is selected, not for a
 * channel you have to go and find first. With nothing selected the first
 * one is the right guess - it is the only one there is, in the case where
 * this matters.
 */
function openRoll(channelId?: string) {
  const target = channelId ?? rollChannelId.value ?? props.rack.channels[0]?.id ?? null
  rollChannelId.value = target
  return target !== null
}

const rollChannel = computed(() =>
  props.rack.channels.find((c) => c.id === rollChannelId.value) ?? null,
)

function toggleRoll(channel: RackChannel) {
  rollChannelId.value = rollChannelId.value === channel.id ? null : channel.id
}

/** A note channel's step row stops being editable and becomes a read-only
 *  summary: the squares show which steps the notes fall on, so the row still
 *  says something useful, but clicking it would edit data that no longer
 *  plays. */
function noteSteps(channel: RackChannel): Set<number> {
  const occupied = new Set<number>()
  for (const note of channelNotes(channel)) {
    const from = Math.floor(note.start)
    const to = Math.ceil(note.start + note.length)
    for (let step = from; step < to; step++) occupied.add(step)
  }
  return occupied
}

function isNoteChannel(channel: RackChannel): boolean {
  return channelMode(channel) === 'notes'
}

function startPaint(channel: RackChannel, index: number, event: PointerEvent) {
  if (event.altKey && channel.steps[index]) {
    cycleStepVelocity(channel, index)
    return
  }
  painting.value = !channel.steps[index]
  toggleStep(channel, index)
}

function paintOver(channel: RackChannel, index: number) {
  if (painting.value === null) return
  if (channel.steps[index] === painting.value) return
  channel.steps[index] = painting.value
  changed()
}

function endPaint() {
  painting.value = null
}

function clearChannel(channel: RackChannel) {
  channel.steps = channel.steps.map(() => false)
  changed()
}

function removeChannel(channel: RackChannel) {
  const index = props.rack.channels.indexOf(channel)
  if (index !== -1) props.rack.channels.splice(index, 1)
  changed()
}

function onPick(payload: { sourceUrl: string; sourceLabel: string }) {
  pickerOpen.value = false
  emit('addChannel', payload)
}

function setLayout(stepsPerBar: number, bars: number) {
  const wasPlaying = playing.value
  stop()
  props.rack.stepsPerBar = stepsPerBar
  props.rack.bars = bars
  resizeChannelSteps(props.rack)
  changed()
  if (wasPlaying) play()
}

/**
 * Swing retimes every odd step, so a loop already scheduled against the old
 * feel is restarted rather than left to mix the two for a bar.
 */
function setSwing(percent: number) {
  const wasPlaying = playing.value
  if (wasPlaying) stop()
  props.rack.swing = Math.max(0, Math.min(1, percent / 100))
  changed()
  if (wasPlaying) play()
}

const CHANNEL_PALETTE = ['#24e1c0', '#38bdf8', '#f0b429', '#34d399', '#f43f5e', '#a78bfa', '#fb923c', '#e879f9']

function cycleColor(channel: RackChannel) {
  const current = channel.color ?? CHANNEL_PALETTE[0]
  const index = CHANNEL_PALETTE.indexOf(current)
  channel.color = CHANNEL_PALETTE[(index + 1) % CHANNEL_PALETTE.length]
  changed()
}

function moveChannel(channel: RackChannel, delta: number) {
  const list = props.rack.channels
  const from = list.indexOf(channel)
  const to = from + delta
  if (from === -1 || to < 0 || to >= list.length) return
  const [moved] = list.splice(from, 1)
  list.splice(to, 0, moved)
  changed()
}

function toggleEnabled(channel: RackChannel) {
  channel.enabled = channel.enabled === false
  changed()
}

/** Alt+click on a lit step cycles its velocity, the way a rack's accent
 *  levels work; a plain click still toggles the step on or off. */
const STEP_VELOCITIES = [1, 0.75, 0.5, 0.25]
function cycleStepVelocity(channel: RackChannel, index: number) {
  if (!channel.stepVelocity) channel.stepVelocity = channel.steps.map(() => 1)
  const current = channel.stepVelocity[index] ?? 1
  const next = STEP_VELOCITIES[(STEP_VELOCITIES.indexOf(current) + 1) % STEP_VELOCITIES.length]
  channel.stepVelocity[index] = next
  changed()
}

// Tempo and pattern length change what is already scheduled, so the loop is
// restarted rather than left running against the old grid.
watch(() => props.bpm, () => {
  if (playing.value) {
    stop()
    play()
  }
})

onBeforeUnmount(stop)

defineExpose({ stop, openRoll })
</script>

<template>
  <section class="" @pointerup="endPaint" @pointerleave="endPaint">
    <header class="flex flex-wrap items-center gap-2 border-b border-border px-3 py-2">
      <button
        type="button"
        class="rounded-lg px-3 py-1 text-xs font-medium text-white disabled:opacity-40"
        :class="playing ? 'bg-status-failed' : 'accent-gradient'"
        :disabled="!rack.channels.length"
        @click="play"
      >
        {{ playing ? t('rack.stop') : t('rack.play') }}
      </button>

      <button
        type="button"
        class="rounded-lg border border-border px-3 py-1 text-xs text-text-dim hover:text-text"
        @click="pickerOpen = true"
      >
        {{ t('rack.addChannel') }}
      </button>

      <label class="flex items-center gap-1 text-xs text-text-dim">
        {{ t('rack.steps') }}
        <select
          :value="rack.stepsPerBar"
          class="rounded border border-border bg-panel-2 px-1 py-0.5 text-xs text-text"
          @change="setLayout(Number(($event.target as HTMLSelectElement).value), rack.bars)"
        >
          <option v-for="choice in STEPS_PER_BAR_CHOICES" :key="choice" :value="choice">{{ choice }}</option>
        </select>
      </label>

      <label class="flex items-center gap-1 text-xs text-text-dim">
        {{ t('rack.bars') }}
        <select
          :value="rack.bars"
          class="rounded border border-border bg-panel-2 px-1 py-0.5 text-xs text-text"
          @change="setLayout(rack.stepsPerBar, Number(($event.target as HTMLSelectElement).value))"
        >
          <option v-for="choice in BAR_CHOICES" :key="choice" :value="choice">{{ choice }}</option>
        </select>
      </label>

      <span class="text-xs text-text-dim">{{ t('rack.atBpm', { bpm }) }}</span>

      <label class="flex items-center gap-1 text-xs text-text-dim" :title="t('rack.swingHint')">
        {{ t('rack.swing') }}
        <input
          :value="Math.round((rack.swing ?? 0) * 100)"
          type="range" min="0" max="100" step="1" class="w-20"
          @input="setSwing(Number(($event.target as HTMLInputElement).value))"
        />
        <span class="w-7 text-right text-[10px] tabular-nums text-text-faint">{{ Math.round((rack.swing ?? 0) * 100) }}%</span>
      </label>

      <!-- MIDI input: native device, monitoring, recording, panic. -->
      <div
        v-if="nativeAvailable"
        class="flex items-center gap-1 rounded border border-border bg-panel-2/60 px-1.5 py-0.5 text-[10px] text-text-dim"
      >
        <span
          class="led h-[5px] w-[5px]"
          :class="midiStatus?.open ? 'bg-status-done text-status-done' : 'bg-panel-3 text-transparent'"
        ></span>
        <select
          v-if="midiDevices.length"
          :value="midiSelected"
          class="max-w-32 rounded bg-panel px-1 py-0.5 text-[10px] text-text"
          :title="t('rack.midiDevice')"
          @change="onMidiDevice"
        >
          <option v-for="device in midiDevices" :key="device.index" :value="device.index">{{ device.name }}</option>
        </select>
        <button v-else type="button" class="key px-1 text-[10px]" @click="refreshMidiDevices">MIDI</button>
        <button type="button" class="key px-1 text-[10px]" :title="t('rack.midiDevice')" @click="openMidiDevice">⏻</button>
        <button
          type="button"
          class="key px-1 text-[10px]"
          :class="midiMonitor ? 'key-on' : ''"
          :title="t('rack.midiMonitor')"
          @click="setMidiMonitor(!midiMonitor)"
        >MON</button>
        <button
          type="button"
          class="key px-1 text-[10px]"
          :class="midiRecording ? 'key-on' : ''"
          style="--key-accent: var(--color-status-failed)"
          :title="t('rack.midiRecord')"
          @click="toggleMidiRecord"
        >REC</button>
        <button type="button" class="key px-1 text-[10px]" :title="t('rack.midiPanic')" @click="onMidiPanic">■</button>
      </div>
      <span v-else class="text-[9px] text-text-faint">{{ t('rack.midiUnsupported') }}</span>

<div class="ml-auto flex items-center gap-2">
        <label class="flex items-center gap-1 text-xs text-text-dim">
          {{ t('rack.repeats') }}
          <input
            v-model.number="repeats"
            type="number" min="1" max="32"
            class="w-12 rounded border border-border bg-panel-2 px-1 py-0.5 text-xs text-text"
          />
        </label>
        <button
          type="button"
          class="rounded-lg border border-accent1/60 bg-accent1/10 px-3 py-1 text-xs text-text disabled:opacity-40"
          :disabled="!rack.channels.length || bouncing"
          @click="emit('bounce', Math.max(1, repeats))"
        >
          {{ bouncing ? t('rack.bouncing') : t('rack.bounce') }}
        </button>
        <button
          type="button"
          class="rounded-lg border border-accent2/60 bg-accent2/10 px-3 py-1 text-xs text-text disabled:opacity-40"
          :disabled="!rack.channels.length || bouncing || !nativeAvailable"
          :title="nativeAvailable ? t('rack.renderNativeHint') : t('rack.renderNativeUnavailable')"
          @click="emit('bounceNative', Math.max(1, repeats))"
        >
          {{ t('rack.renderNative') }}
        </button>
      </div>
    </header>

    <!-- Patterns. One set of channels, many programs: the row is the pattern
         bank, and the active one is the live channel data. -->
    <div class="flex flex-wrap items-center gap-1 border-b border-border bg-panel-2/30 px-2 py-1">
      <span class="engraved text-[9px] uppercase text-text-faint">{{ t('rack.patterns') }}</span>
      <div class="flex min-w-0 flex-1 items-center gap-1 overflow-x-auto py-0.5">
        <button
          v-for="pattern in rack.patterns"
          :key="pattern.id"
          type="button"
          class="flex shrink-0 items-center gap-1 rounded-sm border px-1.5 py-0.5 text-[10px] transition-colors"
          :class="pattern.id === rack.activePatternId
            ? 'border-accent1/60 bg-accent1/15 text-text'
            : 'border-border bg-panel-2 text-text-dim hover:text-text'"
          @click="choosePattern(pattern.id)"
        >
          <span class="h-1.5 w-1.5 shrink-0 rounded-full" :style="{ background: pattern.color ?? '#24e1c0' }"></span>
          <span class="max-w-24 truncate">{{ pattern.name }}</span>
        </button>
      </div>
      <input
        v-if="activePattern"
        :value="activePattern.name"
        type="text"
        class="w-24 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
        :title="t('rack.renamePattern')"
        @change="onRenamePattern"
      />
      <button type="button" class="key h-5 px-1 text-[10px]" :title="t('rack.patternColor')" @click="onPatternColor">■</button>
      <button type="button" class="key h-5 px-1 text-[10px]" :title="t('rack.addPattern')" @click="onAddPattern">+</button>
      <button type="button" class="key h-5 px-1 text-[10px]" :title="t('rack.duplicatePattern')" @click="onDuplicatePattern">⧉</button>
      <button
        type="button"
        class="key h-5 px-1 text-[10px] text-status-failed/70"
        :disabled="(rack.patterns?.length ?? 0) <= 1"
        :title="t('rack.removePattern')"
        @click="onRemovePattern"
      >✕</button>
    </div>

    <p v-if="!rack.channels.length" class="px-3 py-4 text-xs text-text-dim">{{ t('rack.empty') }}</p>

    <div v-else class="overflow-x-auto">
      <div class="min-w-max">
        <!-- Step numbers, so a pattern can be talked about by position. -->
        <div class="flex items-center border-b border-border/60 px-2 py-1">
          <div class="w-56 shrink-0"></div>
          <div class="flex gap-0.5">
            <span
              v-for="index in stepIndexes"
              :key="index"
              class="w-6 text-center text-[9px] tabular-nums"
              :class="isBeatStart(index) ? 'text-text-dim' : 'text-transparent'"
            >
              {{ index + 1 }}
            </span>
          </div>
        </div>

        <div
          v-for="channel in rack.channels"
          :key="channel.id"
          class="flex items-center border-b border-border/40 px-2 py-1 last:border-b-0"
          :class="channel.enabled === false ? 'opacity-45' : ''"
        >
          <div class="flex w-80 shrink-0 items-center gap-0.5 pr-2">
            <button
              type="button"
              class="w-5 shrink-0 rounded text-[10px]"
              :class="channel.enabled === false ? 'text-text-faint' : 'text-status-done'"
              :title="t('rack.enabled')"
              @click="toggleEnabled(channel)"
            >
              ⏻
            </button>
            <button
              type="button"
              class="h-4 w-2 shrink-0 rounded-sm border border-black/50"
              :style="{ background: channel.color ?? '#24e1c0' }"
              :title="t('rack.color')"
              @click="cycleColor(channel)"
            ></button>
            <button
              type="button"
              class="w-5 shrink-0 rounded px-0.5 text-[10px] font-semibold"
              :class="channel.settings.muted ? 'bg-status-failed/30 text-status-failed' : 'text-text-dim hover:text-text'"
              :title="t('rack.mute')"
              @click="channel.settings.muted = !channel.settings.muted; changed()"
            >
              M
            </button>
            <button
              type="button"
              class="w-5 shrink-0 rounded px-0.5 text-[10px] font-semibold"
              :class="channel.settings.solo ? 'bg-accent1/30 text-text' : 'text-text-dim hover:text-text'"
              :title="t('rack.solo')"
              @click="channel.settings.solo = !channel.settings.solo; changed()"
            >
              S
            </button>
            <input
              v-model="channel.name"
              type="text"
              class="min-w-0 flex-1 rounded border border-border bg-panel-2 px-1.5 py-0.5 text-[11px] text-text"
              @change="changed()"
            />
            <input
              v-model.number="channel.settings.volume"
              type="range" min="0" max="1.5" step="0.01"
              class="w-10 shrink-0"
              :title="t('rack.volume')"
              @change="changed()"
            />
            <input
              v-model.number="channel.pitch"
              type="number" min="-24" max="24" step="1"
              class="w-9 shrink-0 rounded border border-border bg-panel-2 px-0.5 py-0.5 text-[10px] tabular-nums text-text"
              :title="t('rack.pitch')"
              @change="changed()"
            />
            <button
              type="button"
              class="shrink-0 rounded px-1 text-[10px] transition-colors"
              :class="rollChannelId === channel.id
                ? 'bg-accent1/20 text-accent1'
                : isNoteChannel(channel)
                  ? 'text-accent2 hover:text-text'
                  : 'text-text-dim hover:text-text'"
              :title="t('pianoRoll.open')"
              @click="toggleRoll(channel)"
            >
              ▦
            </button>
            <button
              type="button"
              class="shrink-0 px-1 text-[10px] text-text-dim hover:text-text"
              :title="t('plugins.insert')"
              @click="emit('openPlugins', channel.id)"
            >
              fx
            </button>
            <div class="flex shrink-0 flex-col leading-none">
              <button type="button" class="px-0.5 text-[8px] text-text-faint hover:text-text" :title="t('rack.moveUp')" @click="moveChannel(channel, -1)">▲</button>
              <button type="button" class="px-0.5 text-[8px] text-text-faint hover:text-text" :title="t('rack.moveDown')" @click="moveChannel(channel, 1)">▼</button>
            </div>
            <button
              type="button"
              class="shrink-0 px-1 text-[10px] text-text-dim hover:text-text"
              :title="t('rack.clear')"
              @click="clearChannel(channel)"
            >
              ⌫
            </button>
            <button
              type="button"
              class="shrink-0 px-1 text-[10px] text-status-failed/70 hover:text-status-failed"
              :title="t('rack.removeChannel')"
              @click="removeChannel(channel)"
            >
              ✕
            </button>
          </div>

          <div class="flex gap-0.5">
            <button
              v-for="index in stepIndexes"
              :key="index"
              type="button"
              class="h-6 w-6 rounded-sm border transition-colors"
              :class="[
                isNoteChannel(channel)
                  ? (noteSteps(channel).has(index)
                      ? 'cursor-default border-accent2/70 bg-accent2/60'
                      : 'cursor-default border-border/30 bg-panel-2/20')
                  : channel.steps[index]
                    ? 'border-accent1 bg-accent1'
                    : isBarStart(index)
                      ? 'border-border bg-panel-2'
                      : isBeatStart(index)
                        ? 'border-border/70 bg-panel-2/70'
                        : 'border-border/40 bg-panel-2/30',
                currentStep === index ? 'ring-1 ring-inset ring-text' : '',
              ]"
              :style="!isNoteChannel(channel) && channel.steps[index]
                ? { opacity: String(0.35 + 0.65 * (channel.stepVelocity?.[index] ?? 1)) }
                : undefined"
              :disabled="isNoteChannel(channel)"
              :title="isNoteChannel(channel)
                ? t('pianoRoll.stepsLocked')
                : t('rack.stepHint', { v: Math.round((channel.stepVelocity?.[index] ?? 1) * 100) })"
              @pointerdown="startPaint(channel, index, $event)"
              @pointerenter="paintOver(channel, index)"
            ></button>
          </div>
        </div>
      </div>
    </div>

    <div v-if="rollChannel" class="border-t border-border p-2">
      <PianoRoll
        :channel="rollChannel"
        :total-steps="totalSteps"
        :steps-per-bar="rack.stepsPerBar"
        :playhead="playing ? currentStep : null"
        :ghost-channels="rack.channels.filter((c) => c.id !== rollChannel?.id)"
        :bpm="bpm"
        @change="changed()"
        @close="rollChannelId = null"
      />
      <InstrumentPanel class="mt-2" :channel="rollChannel" @change="changed" />
    </div>

    <LibraryPicker v-if="pickerOpen" @pick="onPick" @close="pickerOpen = false" />
  </section>
</template>
