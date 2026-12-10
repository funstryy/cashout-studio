<script setup lang="ts">
import { computed, onBeforeUnmount, ref } from 'vue'

const props = withDefaults(
  defineProps<{
    modelValue: number
    min?: number
    max?: number
    step?: number
    defaultValue?: number
    /** Bipolar sweeps from center (12 o'clock), ideal for Pan and EQ gain. */
    bipolar?: boolean
    size?: number
    accent?: string
    label?: string
    valueText?: string
    title?: string
  }>(),
  {
    min: 0,
    max: 1,
    step: 0.01,
    defaultValue: 0,
    bipolar: false,
    size: 32,
    accent: 'var(--color-accent1)',
    label: '',
    valueText: '',
    title: '',
  },
)

const emit = defineEmits<{
  'update:modelValue': [value: number]
}>()

const dragging = ref(false)
let startY = 0
let startVal = 0

const START_DEG = -135
const END_DEG = 135
const SWEEP_DEG = END_DEG - START_DEG

const norm = computed(() => {
  const span = props.max - props.min
  if (span <= 0) return 0
  return Math.max(0, Math.min(1, (props.modelValue - props.min) / span))
})

const angleDeg = computed(() => START_DEG + norm.value * SWEEP_DEG)

const cx = 18
const cy = 18
const r = 13

function polar(deg: number): { x: number; y: number } {
  const rad = ((deg - 90) * Math.PI) / 180
  return { x: cx + r * Math.cos(rad), y: cy + r * Math.sin(rad) }
}

function arcPath(fromDeg: number, toDeg: number): string {
  if (Math.abs(toDeg - fromDeg) < 0.5) return ''
  const a = Math.min(fromDeg, toDeg)
  const b = Math.max(fromDeg, toDeg)
  const start = polar(a)
  const end = polar(b)
  const large = b - a > 180 ? 1 : 0
  return `M ${start.x.toFixed(2)} ${start.y.toFixed(2)} A ${r} ${r} 0 ${large} 1 ${end.x.toFixed(2)} ${end.y.toFixed(2)}`
}

const trackPath = computed(() => arcPath(START_DEG, END_DEG))

const valuePath = computed(() => {
  if (props.bipolar) {
    const midNorm = Math.max(0, Math.min(1, (0 - props.min) / (props.max - props.min || 1)))
    const midDeg = START_DEG + midNorm * SWEEP_DEG
    return arcPath(midDeg, angleDeg.value)
  }
  return arcPath(START_DEG, angleDeg.value)
})

const pointerEnd = computed(() => {
  const rad = ((angleDeg.value - 90) * Math.PI) / 180
  return {
    x: cx + (r - 2.5) * Math.cos(rad),
    y: cy + (r - 2.5) * Math.sin(rad),
  }
})

function clampAndStep(raw: number): number {
  const clamped = Math.max(props.min, Math.min(props.max, raw))
  const s = props.step || 0.01
  const snapped = Math.round((clamped - props.min) / s) * s + props.min
  return Number(snapped.toFixed(4))
}

function onPointerDown(e: PointerEvent) {
  if (e.button !== 0) return
  e.preventDefault()
  e.stopPropagation()
  dragging.value = true
  startY = e.clientY
  startVal = props.modelValue
  window.addEventListener('pointermove', onPointerMove)
  window.addEventListener('pointerup', onPointerUp)
}

function onPointerMove(e: PointerEvent) {
  if (!dragging.value) return
  const dy = startY - e.clientY
  const sensitivity = e.shiftKey ? 450 : 140
  const delta = (dy / sensitivity) * (props.max - props.min)
  emit('update:modelValue', clampAndStep(startVal + delta))
}

function onPointerUp() {
  dragging.value = false
  window.removeEventListener('pointermove', onPointerMove)
  window.removeEventListener('pointerup', onPointerUp)
}

function onWheel(e: WheelEvent) {
  e.preventDefault()
  const dir = e.deltaY < 0 ? 1 : -1
  const stepSize = (props.max - props.min) / (e.shiftKey ? 100 : 28)
  emit('update:modelValue', clampAndStep(props.modelValue + dir * stepSize))
}

function onDblClick(e: MouseEvent) {
  e.stopPropagation()
  emit('update:modelValue', clampAndStep(props.defaultValue))
}

onBeforeUnmount(() => {
  window.removeEventListener('pointermove', onPointerMove)
  window.removeEventListener('pointerup', onPointerUp)
})
</script>

<template>
  <div
    class="inline-flex select-none flex-col items-center gap-0.5"
    :title="title || (label ? `${label} (drag or double-click to reset)` : 'Drag or double-click to reset')"
  >
    <svg
      :width="size"
      :height="size"
      viewBox="0 0 36 36"
      class="cursor-ns-resize overflow-visible"
      @pointerdown="onPointerDown"
      @wheel="onWheel"
      @dblclick="onDblClick"
    >
      <!-- Outer arc track -->
      <path
        :d="trackPath"
        fill="none"
        stroke="var(--color-border-strong)"
        stroke-width="2.6"
        stroke-linecap="round"
      />
      <!-- Active value arc -->
      <path
        v-if="valuePath"
        :d="valuePath"
        fill="none"
        :stroke="accent"
        stroke-width="2.6"
        stroke-linecap="round"
      />
      <!-- Machined center cap -->
      <circle
        :cx="cx"
        :cy="cy"
        r="9.2"
        fill="var(--color-panel-3)"
        :stroke="dragging ? accent : 'var(--color-border-strong)'"
        stroke-width="1"
      />
      <!-- Indicator line -->
      <line
        :x1="cx"
        :y1="cy"
        :x2="pointerEnd.x"
        :y2="pointerEnd.y"
        :stroke="dragging ? accent : 'var(--color-text)'"
        stroke-width="1.6"
        stroke-linecap="round"
      />
    </svg>
    <span v-if="label" class="text-[8px] font-semibold uppercase tracking-wider text-text-faint leading-none">
      {{ label }}
    </span>
    <span v-if="valueText" class="text-[9px] tabular-nums text-text-dim leading-none">
      {{ valueText }}
    </span>
  </div>
</template>
