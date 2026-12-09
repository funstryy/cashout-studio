<script setup lang="ts">
/**
 * The automation editor.
 *
 * One clip at a time is edited on a normalized canvas (x = position in the
 * clip, y = value), which is exactly how the engine stores it: resizing the
 * clip stretches the shape instead of moving every point. Points can be
 * added, dragged, right-clicked away, and given a per-segment interpolation.
 *
 * Every edit goes through `update:clips`; the workspace owns the project and
 * its undo snapshot, so this component holds no project state of its own.
 */
import { computed, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import {
  addPoint,
  createAutomationClip,
  evaluateClip,
  movePoint,
  removePoint,
  sortPoints,
} from '../../audio/automationModel'
import type { AutomationTarget } from '../../audio/automationModel'
import type { AutomationClip, AutomationPoint } from '../../audio/timelineTypes'

const props = defineProps<{
  clips: AutomationClip[]
  targets: AutomationTarget[]
  /** Where the playhead is: a new clip starts here. */
  startSec: number
  /** The clip selected on the Playlist automation lane, if any. */
  selectedId?: string | null
}>()

const emit = defineEmits<{
  'update:clips': [clips: AutomationClip[]]
  select: [id: string]
}>()
const { t } = useI18n()

const selectedPoint = ref<number | null>(null)
const targetToAdd = ref(props.targets[0]?.id ?? '')
const canvas = ref<HTMLElement | null>(null)
let dragging: number | null = null

const selected = computed(() => props.clips.find((clip) => clip.id === props.selectedId) ?? null)

function publish() {
  emit('update:clips', [...props.clips])
}

function targetLabel(id: string): string {
  return props.targets.find((target) => target.id === id)?.label ?? id
}

function addClip() {
  if (!targetToAdd.value) return
  const clip = createAutomationClip(targetToAdd.value, props.startSec)
  props.clips.push(clip)
  emit('select', clip.id)
  publish()
}

function duplicateClip(clip: AutomationClip) {
  const copy: AutomationClip = JSON.parse(JSON.stringify(clip))
  copy.id = crypto.randomUUID()
  copy.name = `${clip.name ?? targetLabel(clip.target)} copy`
  copy.startSec += clip.lengthSec
  props.clips.push(copy)
  emit('select', copy.id)
  publish()
}

function removeClip(id: string) {
  const index = props.clips.findIndex((clip) => clip.id === id)
  if (index >= 0) props.clips.splice(index, 1)
  if (props.selectedId === id) emit('select', props.clips[0]?.id ?? '')
  publish()
}

/** Samples the curve so the drawn line is the evaluated one, not the raw points. */
function curvePoints(clip: AutomationClip): string {
  const view: AutomationClip = { ...clip, enabled: true, loop: false }
  const points: string[] = []
  for (let i = 0; i <= 40; i++) {
    const t = i / 40
    const value = evaluateClip(view, clip.startSec + t * clip.lengthSec) ?? 0
    points.push(`${(t * 100).toFixed(2)},${((1 - value) * 100).toFixed(2)}`)
  }
  return points.join(' ')
}

function positionFrom(event: PointerEvent): { position: number; value: number } {
  const rect = canvas.value!.getBoundingClientRect()
  return {
    position: Math.max(0, Math.min(1, (event.clientX - rect.left) / rect.width)),
    value: Math.max(0, Math.min(1, 1 - (event.clientY - rect.top) / rect.height)),
  }
}

function onCanvasDown(event: PointerEvent) {
  const clip = selected.value
  if (!clip) return
  const { position, value } = positionFrom(event)
  addPoint(clip, position, value)
  selectedPoint.value = clip.points.findIndex((point) => Math.abs(point.position - position) < 1e-6)
  publish()
}

function onPointDown(index: number, event: PointerEvent) {
  event.stopPropagation()
  selectedPoint.value = index
  dragging = index
  window.addEventListener('pointermove', onDrag)
  window.addEventListener('pointerup', onUp, { once: true })
}

function onDrag(event: PointerEvent) {
  const clip = selected.value
  if (dragging === null || !clip) return
  const { position, value } = positionFrom(event)
  movePoint(clip, dragging, position, value)
  publish()
}

function onUp() {
  dragging = null
  window.removeEventListener('pointermove', onDrag)
}

function removePointAt(clip: AutomationClip, index: number) {
  removePoint(clip, index)
  selectedPoint.value = null
  publish()
}

function setCurve(clip: AutomationClip, curve: AutomationPoint['curve']) {
  const point = clip.points[selectedPoint.value ?? -1]
  if (!point) return
  point.curve = curve
  publish()
}

function setPointField(clip: AutomationClip, field: 'position' | 'value', raw: string) {
  const point = clip.points[selectedPoint.value ?? -1]
  if (!point) return
  const value = Math.max(0, Math.min(1, Number(raw) || 0))
  if (field === 'value') point.value = value
  else point.position = value
  clip.points = sortPoints(clip.points)
  publish()
}

function setClipField(clip: AutomationClip, field: 'startSec' | 'lengthSec', raw: string) {
  const value = Math.max(0, Number(raw) || 0)
  if (field === 'lengthSec') clip.lengthSec = Math.max(0.05, value)
  else clip.startSec = value
  publish()
}

function toggle(clip: AutomationClip, field: 'enabled' | 'loop') {
  clip[field] = !clip[field]
  publish()
}
</script>

<template>
  <section class="space-y-1.5">
    <!-- Add a clip for any parameter that actually exists -->
    <div class="flex flex-wrap items-center gap-1">
      <select v-model="targetToAdd" class="min-w-0 flex-1 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text">
        <option v-for="target in targets" :key="target.id" :value="target.id">{{ target.label }}</option>
      </select>
      <button
        type="button"
        class="key px-2 py-0.5 text-[10px]"
        :disabled="!targets.length"
        @click="addClip"
      >{{ t('automation.add') }}</button>
    </div>
    <p v-if="!targets.length" class="text-[10px] text-text-faint">{{ t('automation.noTargets') }}</p>

    <!-- Clip list -->
    <ul class="max-h-28 space-y-0.5 overflow-y-auto">
      <li v-for="clip in clips" :key="clip.id" class="flex items-center gap-1">
        <button
          type="button"
          class="min-w-0 flex-1 truncate rounded border px-1 py-0.5 text-left text-[10px]"
          :class="selectedId === clip.id ? 'border-accent1/60 bg-accent1/10 text-text' : 'border-border bg-panel text-text-dim hover:text-text'"
          @click="emit('select', clip.id); selectedPoint = null"
        >{{ targetLabel(clip.target) }}</button>
        <button type="button" class="key h-4 w-4 text-[9px]" :class="clip.enabled ? 'key-on' : ''" @click="toggle(clip, 'enabled')">●</button>
        <button type="button" class="key h-4 w-4 text-[9px]" :class="clip.loop ? 'key-on' : ''" @click="toggle(clip, 'loop')">↻</button>
        <button type="button" class="key h-4 w-4 text-[9px]" @click="duplicateClip(clip)">⧉</button>
        <button type="button" class="key h-4 w-4 text-[9px] text-status-failed" @click="removeClip(clip.id)">✕</button>
      </li>
    </ul>

    <!-- Curve editor -->
    <div v-if="selected" class="space-y-1">
      <div class="flex items-center gap-1 text-[9px] text-text-dim">
        <span>{{ t('automation.start') }}</span>
        <input
          :value="selected.startSec.toFixed(2)"
          type="number" min="0" step="0.25"
          class="w-14 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
          @change="setClipField(selected, 'startSec', ($event.target as HTMLInputElement).value)"
        />
        <span>{{ t('automation.length') }}</span>
        <input
          :value="selected.lengthSec.toFixed(2)"
          type="number" min="0.05" step="0.25"
          class="w-14 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
          @change="setClipField(selected, 'lengthSec', ($event.target as HTMLInputElement).value)"
        />
        <span class="ml-auto tabular-nums text-text-faint">{{ selected.points.length }} pts</span>
      </div>

      <div
        ref="canvas"
        class="well relative h-28 w-full cursor-crosshair overflow-hidden"
        @pointerdown="onCanvasDown"
      >
        <svg class="pointer-events-none absolute inset-0 h-full w-full" viewBox="0 0 100 100" preserveAspectRatio="none">
          <line x1="0" y1="50" x2="100" y2="50" stroke="rgba(255,255,255,0.08)" stroke-width="1" vector-effect="non-scaling-stroke" />
          <polyline
            :points="curvePoints(selected)"
            fill="none"
            stroke="var(--color-accent1)"
            stroke-width="1.5"
            vector-effect="non-scaling-stroke"
          />
        </svg>
        <button
          v-for="(point, index) in selected.points"
          :key="index"
          type="button"
          class="absolute h-2 w-2 -translate-x-1/2 translate-y-1/2 rounded-full border"
          :class="selectedPoint === index
            ? 'border-white bg-accent1'
            : 'border-accent1/70 bg-panel'"
          :style="{ left: `${point.position * 100}%`, top: `${(1 - point.value) * 100}%` }"
          @pointerdown="onPointDown(index, $event)"
          @contextmenu.prevent="removePointAt(selected, index)"
        ></button>
      </div>

      <div v-if="selectedPoint !== null && selected.points[selectedPoint]" class="flex items-center gap-1 text-[9px] text-text-dim">
        <span>{{ t('automation.point') }}</span>
        <input
          :value="selected.points[selectedPoint].position.toFixed(2)"
          type="number" min="0" max="1" step="0.01"
          class="w-14 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
          @change="setPointField(selected, 'position', ($event.target as HTMLInputElement).value)"
        />
        <input
          :value="selected.points[selectedPoint].value.toFixed(2)"
          type="number" min="0" max="1" step="0.01"
          class="w-14 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
          @change="setPointField(selected, 'value', ($event.target as HTMLInputElement).value)"
        />
        <select
          :value="selected.points[selectedPoint].curve"
          class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
          @change="setCurve(selected, ($event.target as HTMLSelectElement).value as AutomationPoint['curve'])"
        >
          <option value="step">{{ t('automation.step') }}</option>
          <option value="linear">{{ t('automation.linear') }}</option>
          <option value="smooth">{{ t('automation.smooth') }}</option>
        </select>
        <button type="button" class="key h-4 px-1 text-[9px] text-status-failed" @click="removePointAt(selected, selectedPoint)">✕</button>
      </div>
      <p v-else class="text-[9px] text-text-faint">{{ t('automation.hint') }}</p>
    </div>
  </section>
</template>
