<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import type { Clip } from '../../audio/timelineTypes'
import DawButton from '../shared/daw/DawButton.vue'

const MIN_CLIP_SEC = 0.05
const SNAP_PX = 8
const DEFAULT_FADE = 0.015

const props = defineProps<{
  clip: Clip
  pxPerSecond: number
  buffer: AudioBuffer | null
  snapCandidates: number[]
  selected: boolean
  /** The track's colour, so a clip reads as belonging to its lane. */
  color?: string
}>()

const emit = defineEmits<{
  move: [timelineStart: number]
  trim: [payload: { trimStart: number; trimEnd: number; timelineStart: number }]
  dragEnd: []
  select: []
  remove: []
  duplicate: []
  splitAt: []
  toggleMute: []
  fade: [payload: { fadeIn: number; fadeOut: number }]
  setGain: [gain: number]
}>()

const canvasEl = ref<HTMLCanvasElement | null>(null)
const menuOpen = ref(false)
const menuAt = ref({ x: 0, y: 0 })

const duration = computed(() => props.clip.trimEnd - props.clip.trimStart)
const left = computed(() => props.clip.timelineStart * props.pxPerSecond)
const width = computed(() => Math.max(4, duration.value * props.pxPerSecond))
const accent = computed(() => props.color ?? 'var(--color-accent1)')
const gainDb = computed(() => {
  const gain = props.clip.gain ?? 1
  return gain <= 0.0001 ? '−∞' : `${(20 * Math.log10(gain)).toFixed(1)}`
})

type DragMode = 'move' | 'trim-left' | 'trim-right'
let dragMode: DragMode | null = null
let dragStartClientX = 0
let dragStartTimelineStart = 0
let dragStartTrimStart = 0
let dragStartTrimEnd = 0
let dragCandidates: number[] = []

function snap(value: number): number {
  const thresholdSec = SNAP_PX / props.pxPerSecond
  let best = value
  let bestDist = thresholdSec
  for (const c of dragCandidates) {
    const d = Math.abs(c - value)
    if (d < bestDist) {
      bestDist = d
      best = c
    }
  }
  return best
}

function onPointerDown(mode: DragMode, evt: PointerEvent): void {
  if (evt.button !== 0) return
  evt.stopPropagation()
  emit('select')
  dragMode = mode
  dragStartClientX = evt.clientX
  dragStartTimelineStart = props.clip.timelineStart
  dragStartTrimStart = props.clip.trimStart
  dragStartTrimEnd = props.clip.trimEnd
  const ownStart = props.clip.timelineStart
  const ownEnd = props.clip.timelineStart + duration.value
  dragCandidates = props.snapCandidates.filter((c) => Math.abs(c - ownStart) > 1e-6 && Math.abs(c - ownEnd) > 1e-6)
  window.addEventListener('pointermove', onPointerMove)
  window.addEventListener('pointerup', onPointerUp)
}

function onPointerMove(evt: PointerEvent): void {
  if (!dragMode) return
  const deltaSec = (evt.clientX - dragStartClientX) / props.pxPerSecond

  if (dragMode === 'move') {
    const raw = Math.max(0, dragStartTimelineStart + deltaSec)
    emit('move', snap(raw))
  } else if (dragMode === 'trim-left') {
    const maxStart = dragStartTrimEnd - MIN_CLIP_SEC
    const rawTrimStart = Math.max(0, Math.min(dragStartTrimStart + deltaSec, maxStart))
    const rawTimelineStart = dragStartTimelineStart + (rawTrimStart - dragStartTrimStart)
    const snappedTimelineStart = snap(rawTimelineStart)
    const appliedDelta = snappedTimelineStart - dragStartTimelineStart
    emit('trim', {
      trimStart: dragStartTrimStart + appliedDelta,
      trimEnd: dragStartTrimEnd,
      timelineStart: snappedTimelineStart,
    })
  } else {
    const minEnd = dragStartTrimStart + MIN_CLIP_SEC
    const maxEnd = props.buffer ? props.buffer.duration : Infinity
    const rawTrimEnd = Math.max(minEnd, Math.min(dragStartTrimEnd + deltaSec, maxEnd))
    const rawEndOnTimeline = dragStartTimelineStart + (rawTrimEnd - dragStartTrimStart)
    const snappedEndOnTimeline = snap(rawEndOnTimeline)
    emit('trim', {
      trimStart: dragStartTrimStart,
      trimEnd: dragStartTrimStart + (snappedEndOnTimeline - dragStartTimelineStart),
      timelineStart: dragStartTimelineStart,
    })
  }
}

function onPointerUp(): void {
  dragMode = null
  window.removeEventListener('pointermove', onPointerMove)
  window.removeEventListener('pointerup', onPointerUp)
  drawPeaks()
  emit('dragEnd')
}

// ───────────── fades ─────────────
//
// Dragged from the top corners, like every arrangement view does it: the
// handle is the fade's end point, and the triangle grows to meet it. The
// values are real - timelineEngine ramps the clip's gain with them.

let fadeDrag: { side: 'in' | 'out'; startX: number; startIn: number; startOut: number } | null = null

function onFadeDown(side: 'in' | 'out', event: PointerEvent): void {
  if (event.button !== 0) return
  event.stopPropagation()
  event.preventDefault()
  emit('select')
  fadeDrag = {
    side,
    startX: event.clientX,
    startIn: props.clip.fadeIn ?? DEFAULT_FADE,
    startOut: props.clip.fadeOut ?? DEFAULT_FADE,
  }
  window.addEventListener('pointermove', onFadeMove)
  window.addEventListener('pointerup', onFadeUp, { once: true })
}

function onFadeMove(event: PointerEvent): void {
  if (!fadeDrag) return
  const delta = (event.clientX - fadeDrag.startX) / props.pxPerSecond
  const max = Math.max(0, duration.value / 2)
  const clamp = (value: number) => Math.max(0, Math.min(max, value))
  if (fadeDrag.side === 'in') {
    emit('fade', { fadeIn: clamp(fadeDrag.startIn + delta), fadeOut: fadeDrag.startOut })
  } else {
    emit('fade', { fadeIn: fadeDrag.startIn, fadeOut: clamp(fadeDrag.startOut - delta) })
  }
}

function onFadeUp(): void {
  fadeDrag = null
  window.removeEventListener('pointermove', onFadeMove)
  emit('dragEnd')
}

// ───────────── menu ─────────────

function openMenu(event: MouseEvent): void {
  event.preventDefault()
  menuAt.value = { x: event.clientX, y: event.clientY }
  menuOpen.value = true
  void nextTick(() => window.addEventListener('pointerdown', closeMenu, { once: true }))
}

function closeMenu(): void {
  menuOpen.value = false
}

function run(action: () => void): void {
  menuOpen.value = false
  action()
}

// Deliberately only recomputed on buffer load and drag-end (pointerup), not
// on every pointermove - recomputing RMS peaks continuously while dragging a
// long clip would visibly stutter. During a drag the existing bitmap just
// stretches with the container (a stale-but-cheap visual, sharp again once
// the drag ends and this redraws at the final size).
function drawPeaks(): void {
  const canvas = canvasEl.value
  const buffer = props.buffer
  if (!canvas || !buffer) return
  const dpr = window.devicePixelRatio || 1
  const rect = canvas.getBoundingClientRect()
  const w = Math.max(1, rect.width)
  const h = Math.max(1, rect.height || 28)
  canvas.width = w * dpr
  canvas.height = h * dpr
  const ctx = canvas.getContext('2d')
  if (!ctx) return
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  ctx.clearRect(0, 0, w, h)

  const sampleRate = buffer.sampleRate
  const startSample = Math.max(0, Math.floor(props.clip.trimStart * sampleRate))
  const endSample = Math.min(buffer.length, Math.floor(props.clip.trimEnd * sampleRate))
  const totalSamples = Math.max(1, endSample - startSample)
  const barCount = Math.max(1, Math.min(300, Math.round(w / 2)))
  const blockSize = Math.max(1, Math.floor(totalSamples / barCount))
  const channel = buffer.getChannelData(0)

  ctx.fillStyle = props.clip.muted ? 'rgba(130,150,171,0.5)' : 'rgba(255,255,255,0.75)'
  for (let i = 0; i < barCount; i++) {
    const start = startSample + i * blockSize
    let sum = 0
    let count = 0
    for (let j = 0; j < blockSize && start + j < endSample; j++) {
      const v = channel[start + j]
      sum += v * v
      count++
    }
    const rms = count > 0 ? Math.sqrt(sum / count) : 0
    const barHeight = Math.max(1, rms * h)
    const x = (i / barCount) * w
    const barWidth = Math.max(1, w / barCount - 1)
    ctx.fillRect(x, (h - barHeight) / 2, barWidth, barHeight)
  }
}

watch(() => [props.buffer, props.clip.muted], drawPeaks)
onMounted(drawPeaks)
onBeforeUnmount(() => {
  window.removeEventListener('pointermove', onPointerMove)
  window.removeEventListener('pointerup', onPointerUp)
  window.removeEventListener('pointermove', onFadeMove)
})
</script>

<template>
  <div
    class="group/clip absolute top-1.5 h-[62px] select-none overflow-hidden rounded border transition-colors"
    :class="selected
      ? 'border-accent1 bg-panel-3/95 shadow-[0_0_0_1px_rgba(36,225,192,0.35),0_4px_12px_rgba(0,0,0,0.45)]'
      : 'border-border-strong/80 bg-panel-2/90 hover:border-text-faint/50 shadow-[0_2px_6px_rgba(0,0,0,0.35)]'"
    :style="{
      left: left + 'px',
      width: width + 'px',
      borderLeftColor: accent,
      borderLeftWidth: '3px',
      opacity: clip.muted ? '0.48' : undefined,
    }"
    @contextmenu="openMenu"
  >
    <div class="flex h-full cursor-grab flex-col active:cursor-grabbing" @pointerdown="onPointerDown('move', $event)">
      <!-- Ableton/Bitwig-style colored clip header strip -->
      <div
        class="flex h-[18px] shrink-0 items-center justify-between gap-1 border-b border-border/50 px-1.5 text-[10px]"
        :style="{ background: `color-mix(in srgb, ${accent} 14%, transparent)` }"
      >
        <span class="truncate font-medium tracking-tight text-text">{{ clip.sourceLabel }}</span>
        <span class="flex shrink-0 items-center gap-0.5">
          <span v-if="(clip.gain ?? 1) !== 1" class="tabular-nums text-[9px] text-accent2">{{ gainDb }} dB</span>
          <DawButton
            size="xs"
            class="h-3.5 px-1 text-[8px]"
            :active="clip.muted"
            accent="var(--color-status-failed)"
            :title="clip.muted ? 'Unmute' : 'Mute'"
            @pointerdown.stop
            @click.stop="emit('toggleMute')"
          >M</DawButton>
          <DawButton
            size="xs"
            variant="danger"
            class="h-3.5 px-1 text-[8px] opacity-0 transition-opacity group-hover/clip:opacity-100"
            @pointerdown.stop
            @click.stop="emit('remove')"
          >✕</DawButton>
        </span>
      </div>
      <div class="relative min-h-0 flex-1 bg-bg/50">
        <canvas ref="canvasEl" class="h-full w-full"></canvas>
      </div>
    </div>

    <!-- Fade ramps. The gradient is the fade, the handle is its end point. -->
    <div
      v-if="(clip.fadeIn ?? 0) > 0"
      class="pointer-events-none absolute bottom-0 left-0 top-0"
      :style="{
        width: `${(clip.fadeIn ?? 0) * pxPerSecond}px`,
        background: 'linear-gradient(to right, rgba(9,11,15,0.78), rgba(9,11,15,0))',
      }"
    ></div>
    <div
      v-if="(clip.fadeOut ?? 0) > 0"
      class="pointer-events-none absolute bottom-0 right-0 top-0"
      :style="{
        width: `${(clip.fadeOut ?? 0) * pxPerSecond}px`,
        background: 'linear-gradient(to left, rgba(9,11,15,0.78), rgba(9,11,15,0))',
      }"
    ></div>
    <button
      type="button"
      class="absolute left-0 top-0 z-10 h-2.5 w-2.5 cursor-ew-resize rounded-br-sm bg-white/30 opacity-0 transition-opacity hover:bg-accent1 group-hover/clip:opacity-100"
      title="Fade in"
      @pointerdown="onFadeDown('in', $event)"
    ></button>
    <button
      type="button"
      class="absolute right-0 top-0 z-10 h-2.5 w-2.5 cursor-ew-resize rounded-bl-sm bg-white/30 opacity-0 transition-opacity hover:bg-accent1 group-hover/clip:opacity-100"
      title="Fade out"
      @pointerdown="onFadeDown('out', $event)"
    ></button>

    <div class="absolute left-0 top-0 h-full w-1.5 cursor-ew-resize opacity-0 transition-opacity hover:bg-accent1/35 group-hover/clip:opacity-100" @pointerdown="onPointerDown('trim-left', $event)"></div>
    <div class="absolute right-0 top-0 h-full w-1.5 cursor-ew-resize opacity-0 transition-opacity hover:bg-accent1/35 group-hover/clip:opacity-100" @pointerdown="onPointerDown('trim-right', $event)"></div>

    <!-- Context menu, teleported so a narrow clip cannot clip it. -->
    <Teleport to="body">
      <div
        v-if="menuOpen"
        class="fixed z-[130] w-44 rounded-lg border border-border-strong bg-panel-2 py-1 text-[11px] text-text shadow-2xl"
        :style="{ left: `${menuAt.x}px`, top: `${menuAt.y}px` }"
        @pointerdown.stop
      >
        <DawButton variant="ghost" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('duplicate'))">Duplicate</DawButton>
        <DawButton variant="ghost" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('splitAt'))">Split at playhead</DawButton>
        <DawButton variant="ghost" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('toggleMute'))">{{ clip.muted ? 'Unmute' : 'Mute' }}</DawButton>
        <div class="divider-engraved my-1"></div>
        <DawButton variant="ghost" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('setGain', (clip.gain ?? 1) * 1.122))">Gain +1 dB</DawButton>
        <DawButton variant="ghost" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('setGain', (clip.gain ?? 1) / 1.122))">Gain −1 dB</DawButton>
        <DawButton variant="ghost" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('setGain', 1))">Reset gain</DawButton>
        <DawButton variant="ghost" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('fade', { fadeIn: 0, fadeOut: 0 }))">Reset fades</DawButton>
        <div class="divider-engraved my-1"></div>
        <DawButton variant="danger" class="w-full justify-start rounded-none px-2.5 py-1 text-left" @click="run(() => emit('remove'))">Delete</DawButton>
      </div>
    </Teleport>
  </div>
</template>
