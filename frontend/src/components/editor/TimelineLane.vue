<script setup lang="ts">
import { computed, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import { defaultChannelSettings } from '../../audio/mixerEngine'
import type { ChannelSettings } from '../../audio/mixerEngine'
import { lanePlugins } from '../../audio/timelineTypes'
import type { AppliedPlugin, Clip, TimelineLane } from '../../audio/timelineTypes'
import ChannelStrip from '../shared/ChannelStrip.vue'
import DawButton from '../shared/daw/DawButton.vue'
import DawKnob from '../shared/daw/DawKnob.vue'
import TimelineClip from './TimelineClip.vue'

const props = defineProps<{
  lane: TimelineLane
  index?: number
  pxPerSecond: number
  buffers: Map<string, AudioBuffer>
  snapCandidates: number[]
  selectedClipId: string | null
  widthPx: number
  level?: { peak: number; clipping: boolean }
  /** Whether the voice-conversion action is available in this edition. */
  aiVoices?: boolean
  /** Live take in progress on this lane, drawn as it grows. The real clip
   * only exists once recording stops and the audio has been encoded. */
  recording?: { startSec: number; nowSec: number } | null
}>()

const emit = defineEmits<{
  'update:settings': [settings: ChannelSettings]
  rename: [name: string]
  moveClip: [payload: { clipId: string; timelineStart: number }]
  trimClip: [payload: { clipId: string; trimStart: number; trimEnd: number; timelineStart: number }]
  dragEnd: []
  /** The second value is where on the timeline the click landed, in
   *  seconds - the slice tool needs the point, not just the clip. */
  selectClip: [clipId: string, atSec: number]
  removeClip: [clipId: string]
  removeLane: []
  openPlugins: [pluginPath?: string]
  revoice: []
  dropAudio: [payload: { file: File; timelineStart: number }]
  moveLane: [delta: number]
  setColor: [color: string]
  duplicateClip: [clipId: string]
  splitClip: [clipId: string]
  toggleClipMute: [clipId: string]
  fadeClip: [payload: { clipId: string; fadeIn: number; fadeOut: number }]
  gainClip: [payload: { clipId: string; gain: number }]
}>()

const { t } = useI18n()

const isDragOver = ref(false)

/*
 * The track header.
 *
 * It was a 220px-tall form: a text field, a full channel strip with
 * labelled sliders, and four full-width buttons - per track. Eight tracks
 * filled the window with controls and left no room for the song, which is
 * the opposite of what an arrangement view is for. Every workstation solves
 * this the same way and it is not a matter of taste: the header is one row
 * high, carries only the controls you touch while the transport is
 * rolling - name, mute, solo, level, pan - and everything else lives one
 * click away.
 *
 * So the strip is still here, in full, behind the ⋯ button. Nothing was
 * removed; it stopped being permanently on screen.
 */
const menuOpen = ref(false)

/** Patches one field of the channel without disturbing the rest. */
function setChannel(patch: Partial<ChannelSettings>) {
  emit('update:settings', { ...defaultChannelSettings(), ...props.lane.settings, ...patch })
}

const volume = computed({
  get: () => props.lane.settings?.volume ?? 1,
  set: (v: number) => setChannel({ volume: v }),
})
const pan = computed({
  get: () => props.lane.settings?.pan ?? 0,
  set: (v: number) => setChannel({ pan: v }),
})
const muted = computed({
  get: () => props.lane.settings?.muted ?? false,
  set: (v: boolean) => setChannel({ muted: v }),
})
const solo = computed({
  get: () => props.lane.settings?.solo ?? false,
  set: (v: boolean) => setChannel({ solo: v }),
})

function onDrop(e: DragEvent) {
  isDragOver.value = false
  const file = e.dataTransfer?.files?.[0]
  if (!file) return
  const rect = (e.currentTarget as HTMLElement).getBoundingClientRect()
  const x = Math.max(0, e.clientX - rect.left)
  const timelineStart = Math.max(0, x / props.pxPerSecond)
  emit('dropAudio', { file, timelineStart })
}

/** What has been printed onto this track, oldest first. */
const applied = computed<AppliedPlugin[]>(() => lanePlugins(props.lane))

function appliedTitle(plugin: AppliedPlugin): string {
  const when = new Date(plugin.appliedAt)
  const stamp = Number.isNaN(when.valueOf()) ? '' : when.toLocaleString()
  return `${plugin.name}${stamp ? ` · ${stamp}` : ''}\n${t('plugins.reopenHint')}`
}

/** Where a click on a clip falls on the project timeline. Falls back to the
 *  clip's start when the event carries no coordinates. */
function clipPointSec(clip: Clip, event?: MouseEvent): number {
  if (!event) return clip.timelineStart
  const target = (event.currentTarget as HTMLElement | null)?.getBoundingClientRect()
  if (!target) return clip.timelineStart
  return clip.timelineStart + (event.clientX - target.left) / props.pxPerSecond
}

function bufferFor(clip: Clip): AudioBuffer | null {
  return props.buffers.get(clip.sourceUrl) ?? null
}

/** The track's colour: explicit, or a stable one derived from its name. */
const LANE_COLORS = ['#24e1c0', '#38bdf8', '#f0b429', '#34d399', '#f43f5e', '#a78bfa', '#fb923c', '#e879f9']
const laneColor = computed(() => {
  if (props.lane.color) return props.lane.color
  let hash = 0
  for (let i = 0; i < props.lane.name.length; i++) hash = (hash * 31 + props.lane.name.charCodeAt(i)) >>> 0
  return LANE_COLORS[hash % LANE_COLORS.length]
})

function cycleColor(): void {
  const index = LANE_COLORS.indexOf(laneColor.value)
  emit('setColor', LANE_COLORS[(index + 1) % LANE_COLORS.length])
}
</script>

<template>
  <div class="group/lane flex border-b border-border/70">
    <!-- Compact Pro DAW track header -->
    <div class="relative flex h-[74px] w-56 shrink-0 flex-col justify-center gap-1 border-r border-border bg-panel pl-2.5 pr-2 transition-colors group-hover/lane:bg-panel-2/40">
      <!-- Left-edge track colour bar (click to cycle) -->
      <button
        type="button"
        class="absolute bottom-1 left-0.5 top-1 w-1 rounded-full transition-transform hover:scale-x-125"
        :style="{ background: laneColor }"
        :title="t('timeline.trackColor')"
        @click="cycleColor"
      ></button>

      <div class="flex items-center gap-1">
        <span v-if="index != null" class="shrink-0 text-[9px] font-bold tabular-nums text-text-faint">{{ String(index + 1).padStart(2, '0') }}</span>
        <input
          :value="lane.name"
          :placeholder="t('timeline.trackNamePlaceholder')"
          class="min-w-0 flex-1 rounded-sm bg-transparent px-1 py-0.5 text-[11px] font-medium text-text outline-none transition-colors hover:bg-panel-2/60 focus:bg-bg focus:ring-1 focus:ring-accent1/40"
          @input="emit('rename', ($event.target as HTMLInputElement).value)"
        />
        <DawButton
          size="xs"
          class="px-1 text-[9px] font-semibold"
          :active="applied.length > 0"
          :title="t('plugins.insert')"
          @click="emit('openPlugins')"
        >FX</DawButton>
        <DawButton
          size="xs"
          variant="ghost"
          class="px-1 text-[11px] leading-none"
          :active="menuOpen"
          :title="t('timeline.moreTitle')"
          @click="menuOpen = !menuOpen"
        >&#8943;</DawButton>
      </div>

      <div class="flex items-center gap-1">
        <DawButton
          size="xs"
          class="w-[18px] px-0 font-semibold"
          :active="muted"
          accent="var(--color-status-failed)"
          :title="t('channelStrip.muteTitle')"
          @click="muted = !muted"
        >M</DawButton>
        <DawButton
          size="xs"
          class="w-[18px] px-0 font-semibold"
          :active="solo"
          accent="var(--color-status-queued)"
          :title="t('channelStrip.soloTitle')"
          @click="solo = !solo"
        >S</DawButton>
        <input
          v-model.number="volume"
          type="range" min="0" max="1.5" step="0.01"
          class="min-w-0 flex-1"
          :title="t('channelStrip.volume', { value: Math.round(volume * 100) })"
        />
        <span class="readout-dim w-8 shrink-0 text-right text-[9px]">
          {{ Math.round(volume * 100) }}%
        </span>
      </div>

      <div class="flex items-center gap-1.5">
        <DawKnob
          v-model="pan"
          :min="-1"
          :max="1"
          :step="0.02"
          :default-value="0"
          bipolar
          :size="20"
          accent="var(--color-accent2)"
          :title="t('channelStrip.pan', { value: pan.toFixed(2) })"
        />
        <span class="shrink-0 text-[8px] font-semibold uppercase tracking-wider text-text-faint">PAN</span>
        <!-- Continuous channel level meter -->
        <div class="meter-well h-[6px] min-w-0 flex-1">
          <div
            class="meter-fill transition-all duration-75 ease-out"
            :style="{
              width: `${Math.min(100, Math.round((level?.peak ?? 0) * 100))}%`,
              background: level?.clipping ? 'var(--color-status-failed)' : laneColor,
              color: level?.clipping ? 'var(--color-status-failed)' : laneColor,
            }"
          />
        </div>
      </div>

      <!-- Track overflow popover -->
      <div
        v-if="menuOpen"
        class="absolute left-1 top-[72px] z-30 max-h-[60vh] w-64 space-y-1.5 overflow-y-auto rounded-lg border border-border-strong bg-panel p-2 shadow-2xl"
      >
        <ChannelStrip
          :model-value="lane.settings"
          :label="lane.name"
          show-pan-mute-solo
          :level="level?.peak || 0"
          :clipping="level?.clipping || false"
          @update:model-value="(v) => emit('update:settings', v)"
          @reset="emit('update:settings', defaultChannelSettings())"
        />
        <DawButton class="w-full py-1 text-[11px]" @click="menuOpen = false; emit('openPlugins')">
          {{ t('plugins.insert') }}
        </DawButton>
        <DawButton v-if="aiVoices" class="w-full py-1 text-[11px]" @click="menuOpen = false; emit('revoice')">
          {{ t('revoice.action') }}
        </DawButton>
        <div class="flex gap-1">
          <DawButton class="flex-1 py-1 text-[11px]" @click="emit('moveLane', -1)">
            ↑ {{ t('timeline.moveUp') }}
          </DawButton>
          <DawButton class="flex-1 py-1 text-[11px]" @click="emit('moveLane', 1)">
            ↓ {{ t('timeline.moveDown') }}
          </DawButton>
        </div>

        <!-- What this track has been printed through. Clicking one reopens it
             with the settings that print used. -->
        <div v-if="applied.length" class="max-h-20 space-y-0.5 overflow-y-auto">
          <DawButton
            v-for="(plugin, index) in applied"
            :key="`${plugin.stateKey}-${index}`"
            class="w-full justify-start gap-1 px-1.5 py-0.5 text-left text-[10px]"
            :title="appliedTitle(plugin)"
            @click="menuOpen = false; emit('openPlugins', plugin.path)"
          >
            <span class="shrink-0 tabular-nums opacity-60">{{ index + 1 }}</span>
            <span class="truncate">{{ plugin.name }}</span>
          </DawButton>
        </div>
        <DawButton variant="danger" class="w-full py-1 text-[11px]" @click="emit('removeLane')">
          {{ t('timeline.removeTrack') }}
        </DawButton>
      </div>
    </div>

    <div
      class="relative min-h-20 flex-1 overflow-hidden bg-[#14171d] transition-colors"
      :class="isDragOver ? 'bg-accent1/10 ring-2 ring-inset ring-accent1' : ''"
      :style="{
        minWidth: widthPx + 'px',
        backgroundImage: `repeating-linear-gradient(90deg, rgba(255,255,255,0.035) 0 1px, transparent 1px ${pxPerSecond}px), repeating-linear-gradient(90deg, rgba(255,255,255,0.02) 0 ${pxPerSecond * 4}px, transparent ${pxPerSecond * 4}px ${pxPerSecond * 8}px)`,
      }"
      @dragover.prevent="isDragOver = true"
      @dragleave="isDragOver = false"
      @drop.prevent="onDrop"
    >
      <!-- Drop hint overlay -->
      <div v-if="isDragOver" class="pointer-events-none absolute inset-0 z-10 flex items-center justify-center">
        <span class="rounded-lg bg-accent1/80 px-4 py-2 text-sm font-medium text-white shadow-lg">
          {{ t('timeline.dropHint') }}
        </span>
      </div>
      <TimelineClip
        v-for="clip in lane.clips"
        :key="clip.id"
        :clip="clip"
        :px-per-second="pxPerSecond"
        :buffer="bufferFor(clip)"
        :snap-candidates="snapCandidates"
        :selected="clip.id === selectedClipId"
        :color="laneColor"
        @move="(timelineStart) => emit('moveClip', { clipId: clip.id, timelineStart })"
        @trim="(payload) => emit('trimClip', { clipId: clip.id, ...payload })"
        @drag-end="emit('dragEnd')"
        @select="(e?: MouseEvent) => emit('selectClip', clip.id, clipPointSec(clip, e))"
        @remove="emit('removeClip', clip.id)"
        @duplicate="emit('duplicateClip', clip.id)"
        @split-at="emit('splitClip', clip.id)"
        @toggle-mute="emit('toggleClipMute', clip.id)"
        @fade="(payload) => emit('fadeClip', { clipId: clip.id, ...payload })"
        @set-gain="(gain) => emit('gainClip', { clipId: clip.id, gain })"
      />

      <div
        v-if="recording && recording.nowSec > recording.startSec"
        class="pointer-events-none absolute top-1 bottom-1 rounded border border-status-failed/70 bg-status-failed/20"
        :style="{
          left: recording.startSec * pxPerSecond + 'px',
          width: Math.max(2, (recording.nowSec - recording.startSec) * pxPerSecond) + 'px',
        }"
      >
        <span class="absolute left-1 top-1 flex items-center gap-1 text-[10px] font-medium text-status-failed">
          <span class="h-1.5 w-1.5 animate-pulse rounded-full bg-status-failed"></span>
          {{ t('editor.recording') }}
        </span>
      </div>
    </div>
  </div>
</template>
