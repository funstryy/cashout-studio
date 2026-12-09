<script setup lang="ts">
/**
 * The automation row of the Playlist.
 *
 * Automation clips are arrangement objects like audio clips: they have a
 * position, a length and a curve, and they are dragged and trimmed on the
 * timeline. The full point editing happens in the editor below once a clip is
 * selected, which keeps this row readable at any zoom.
 *
 * During a drag the clip object is updated in place for immediate feedback;
 * one `update` is emitted on release, so the workspace records one undo step
 * per gesture instead of one per pixel.
 */
import { useI18n } from 'vue-i18n'
import { curvePolyline, moveClip, resizeClip } from '../../audio/automationModel'
import type { AutomationTarget } from '../../audio/automationModel'
import type { AutomationClip } from '../../audio/timelineTypes'
import DawButton from '../shared/daw/DawButton.vue'

const props = defineProps<{
  clips: AutomationClip[]
  targets: AutomationTarget[]
  pxPerSecond: number
  widthPx: number
  selectedId: string | null
}>()

const emit = defineEmits<{
  select: [id: string]
  update: [clips: AutomationClip[]]
  add: []
  remove: [id: string]
}>()

const { t } = useI18n()

function label(clip: AutomationClip): string {
  return clip.name ?? props.targets.find((target) => target.id === clip.target)?.label ?? clip.target
}

type DragMode = 'move' | 'left' | 'right'
let drag: { mode: DragMode; clip: AutomationClip; startX: number; startSec: number; startLength: number } | null = null

function onDown(mode: DragMode, clip: AutomationClip, event: PointerEvent) {
  if (event.button !== 0) return
  event.stopPropagation()
  emit('select', clip.id)
  drag = { mode, clip, startX: event.clientX, startSec: clip.startSec, startLength: clip.lengthSec }
  window.addEventListener('pointermove', onMove)
  window.addEventListener('pointerup', onUp, { once: true })
}

function onMove(event: PointerEvent) {
  if (!drag) return
  const delta = (event.clientX - drag.startX) / props.pxPerSecond
  if (drag.mode === 'move') {
    moveClip(drag.clip, drag.startSec + delta)
  } else if (drag.mode === 'right') {
    resizeClip(drag.clip, drag.startLength + delta)
  } else {
    // Trimming the left edge keeps the right edge where it was.
    const end = drag.startSec + drag.startLength
    const start = Math.max(0, Math.min(end - 0.25, drag.startSec + delta))
    drag.clip.startSec = start
    drag.clip.lengthSec = Math.max(0.25, end - start)
  }
}

function onUp() {
  window.removeEventListener('pointermove', onMove)
  if (drag) {
    drag = null
    emit('update', [...props.clips])
  }
}
</script>

<template>
  <div class="flex border-b border-border/60 bg-panel/40">
    <div class="flex h-12 w-56 shrink-0 items-center gap-1 border-r border-black px-1.5">
      <span class="engraved text-[9px] uppercase tracking-wider text-text-faint">{{ t('automation.lane') }}</span>
      <span class="flex-1"></span>
      <DawButton
        class="h-4 px-1 text-[10px]"
        :title="t('automation.add')"
        :disabled="!targets.length"
        @click="emit('add')"
      >+</DawButton>
    </div>

    <div class="relative min-h-12 flex-1" :style="{ minWidth: `${widthPx}px` }">
      <p v-if="!clips.length" class="px-2 py-3 text-[10px] text-text-faint">{{ t('automation.emptyLane') }}</p>
      <div
        v-for="clip in clips"
        :key="clip.id"
        class="absolute top-1 flex h-10 cursor-grab select-none flex-col overflow-hidden rounded-sm border bg-panel-2"
        :class="selectedId === clip.id ? 'border-accent1' : 'border-border'"
        :style="{ left: `${clip.startSec * pxPerSecond}px`, width: `${Math.max(20, clip.lengthSec * pxPerSecond)}px` }"
        :title="label(clip)"
        @pointerdown="onDown('move', clip, $event)"
      >
        <div class="flex items-center gap-1 px-1 text-[9px] text-text-dim">
          <span class="h-1.5 w-1.5 shrink-0 rounded-full" :style="{ background: clip.enabled ? 'var(--color-accent1)' : 'var(--color-text-faint)' }"></span>
          <span class="min-w-0 flex-1 truncate">{{ label(clip) }}</span>
          <DawButton variant="danger" class="h-3 shrink-0 px-0.5 text-[9px]" @pointerdown.stop @click.stop="emit('remove', clip.id)">✕</DawButton>
        </div>
        <svg class="min-h-0 w-full flex-1" viewBox="0 0 1 1" preserveAspectRatio="none">
          <polyline
            :points="curvePolyline(clip)"
            fill="none"
            stroke="var(--color-accent1)"
            stroke-width="1"
            vector-effect="non-scaling-stroke"
          />
        </svg>
        <div class="absolute left-0 top-0 h-full w-1.5 cursor-ew-resize bg-white/10" @pointerdown="onDown('left', clip, $event)"></div>
        <div class="absolute right-0 top-0 h-full w-1.5 cursor-ew-resize bg-white/10" @pointerdown="onDown('right', clip, $event)"></div>
      </div>
    </div>
  </div>
</template>
