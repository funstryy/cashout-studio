<script setup lang="ts">
/**
 * Generative fill, driven from the arrangement.
 *
 * The span comes from the loop region rather than a selection tool of its
 * own: a DAW already has a way to say "these bars", people already know how
 * to set it, and inventing a second range control that meant almost the same
 * thing would be worse than reusing the first.
 *
 * Two buttons, two questions. "Regenerate" replaces a span of one track with
 * something that matches what surrounds it. "Add part" hands the model a
 * bounce of everything playing and asks for a bass line - or keys, or
 * percussion - that sits with it, which arrives as its own lane.
 */
import { computed, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import DawButton from '../shared/daw/DawButton.vue'
import DawSelect from '../shared/daw/DawSelect.vue'
import DawNotice from '../shared/daw/DawNotice.vue'
import * as fill from '../../audio/generativeFill'
import type { TimelineLane } from '../../audio/timelineTypes'

const props = defineProps<{
  lanes: TimelineLane[]
  buffers: Map<string, AudioBuffer>
  loopStart: number
  loopEnd: number
  loopEnabled: boolean
  totalDuration: number
  engineReady: boolean
}>()

const emit = defineEmits<{
  /** A lane's audio was regenerated; the page uploads it and reseats the clips. */
  replaceLane: [payload: { laneIndex: number; buffer: AudioBuffer; label: string }]
  /** A new part was written; the page gives it a lane. */
  newPart: [payload: { buffer: AudioBuffer; name: string }]
  /** Ask the page to set the loop region, so the range control stays one thing. */
  setRange: [payload: { startSec: number; endSec: number }]
}>()

const { t } = useI18n()

const PARTS = ['bass', 'drums', 'keys', 'piano', 'guitar', 'strings', 'synth', 'percussion', 'vocals'] as const

const laneIndex = ref(0)
const prompt = ref('')
const part = ref<string>('bass')
const busy = ref<'' | 'fill' | 'part'>('')
const stage = ref('')
const progress = ref(0)
const error = ref('')

const hasRange = computed(() => props.loopEnabled && props.loopEnd > props.loopStart)
const rangeLabel = computed(() =>
  hasRange.value ? `${props.loopStart.toFixed(1)}s – ${props.loopEnd.toFixed(1)}s` : t('genFill.noRange'),
)

const lane = computed(() => props.lanes[laneIndex.value] ?? null)

/** One buffer for the whole lane, since the engine wants the track, not a clip. */
function laneBuffer(): AudioBuffer | null {
  const current = lane.value
  if (!current?.clips.length) return null
  const first = props.buffers.get(current.clips[0].sourceUrl)
  if (!first) return null
  return fill.bounceArrangement(
    props.buffers,
    [{ clips: current.clips, settings: { muted: false, volume: 1 } }],
    props.totalDuration,
    first.sampleRate,
  )
}

function onProgress(nextStage: string, fraction: number) {
  stage.value = nextStage
  progress.value = Math.round(Math.max(0, Math.min(100, fraction)))
}

async function regenerate() {
  const current = lane.value
  if (!current || !hasRange.value || busy.value) return
  const source = laneBuffer()
  if (!source) {
    error.value = t('genFill.emptyLane')
    return
  }

  busy.value = 'fill'
  error.value = ''
  stage.value = ''
  progress.value = 0
  try {
    const generated = await fill.fillRegion({
      source,
      startSec: props.loopStart,
      endSec: Math.min(props.loopEnd, source.duration),
      prompt: prompt.value.trim(),
      onProgress,
    })
    // Spliced rather than swapped wholesale: the edit must not be able to
    // move anything outside its own span, whatever length the engine returns.
    const merged = fill.spliceRegion(source, generated, props.loopStart,
                                     Math.min(props.loopEnd, source.duration))
    emit('replaceLane', { laneIndex: laneIndex.value, buffer: merged, label: current.name })
  } catch (err) {
    error.value = err instanceof Error ? err.message : String(err)
  } finally {
    busy.value = ''
  }
}

async function generatePart() {
  if (busy.value) return
  const first = props.lanes.flatMap((l) => l.clips).map((c) => props.buffers.get(c.sourceUrl)).find(Boolean)
  if (!first) {
    error.value = t('genFill.emptyProject')
    return
  }
  const arrangement = fill.bounceArrangement(props.buffers, props.lanes, props.totalDuration, first.sampleRate)
  if (!arrangement) {
    error.value = t('genFill.emptyProject')
    return
  }

  busy.value = 'part'
  error.value = ''
  stage.value = ''
  progress.value = 0
  try {
    const generated = await fill.addPart({
      arrangement,
      trackName: part.value,
      prompt: prompt.value.trim(),
      onProgress,
    })
    emit('newPart', { buffer: generated, name: part.value })
  } catch (err) {
    error.value = err instanceof Error ? err.message : String(err)
  } finally {
    busy.value = ''
  }
}
</script>

<template>
  <section class="space-y-2.5">
    <p class="text-xs text-text-dim">{{ t('genFill.subtitle') }}</p>

    <DawNotice v-if="!engineReady" tone="warning">
      {{ t('genFill.engineOffline') }}
    </DawNotice>

    <div class="grid gap-2 sm:grid-cols-[minmax(0,12rem)_minmax(0,1fr)]">
      <label class="text-[11px] text-text-dim">
        {{ t('genFill.track') }}
        <DawSelect
          class="mt-1 w-full"
          :model-value="String(laneIndex)"
          :options="lanes.map((l, index) => ({ value: String(index), label: l.name }))"
          @update:model-value="laneIndex = Number($event)"
        />
      </label>

      <label class="text-[11px] text-text-dim">
        {{ t('genFill.prompt') }}
        <input
          v-model="prompt"
          type="text"
          :placeholder="t('genFill.promptPlaceholder')"
          class="well mt-1 w-full px-2 py-1 text-xs text-text"
        />
      </label>
    </div>

    <div class="flex flex-wrap items-center gap-1.5">
      <span
        class="rounded-[2px] border border-border px-2 py-1 text-[10px] tabular-nums"
        :class="hasRange ? 'border-accent1/40 bg-accent1/10 text-text' : 'bg-panel-2 text-text-dim'"
      >
        {{ t('genFill.range') }}: {{ rangeLabel }}
      </span>
      <DawButton
        variant="primary"
        class="px-2.5 py-1 text-xs"
        :disabled="!hasRange || !engineReady || !!busy"
        @click="regenerate"
      >
        {{ busy === 'fill' ? t('genFill.working') : t('genFill.regenerate') }}
      </DawButton>

      <span class="mx-0.5 h-4 w-px bg-border"></span>

      <DawSelect
        :model-value="part"
        :options="PARTS.map((option) => ({ value: option, label: option }))"
        @update:model-value="part = $event"
      />
      <DawButton
        class="px-2.5 py-1 text-xs"
        :disabled="!engineReady || !!busy"
        @click="generatePart"
      >
        {{ busy === 'part' ? t('genFill.working') : t('genFill.addPart') }}
      </DawButton>
    </div>

    <p class="text-[11px] text-text-dim">
      {{ hasRange ? t('genFill.hintReady') : t('genFill.hintSetLoop') }}
    </p>

    <div v-if="busy" class="space-y-1">
      <div class="h-1.5 overflow-hidden rounded-[2px] bg-panel-2">
        <div class="accent-gradient h-full transition-all" :style="{ width: `${progress}%` }"></div>
      </div>
      <p class="text-[11px] text-text-dim">{{ stage || t('genFill.working') }} · {{ progress }}%</p>
    </div>

    <DawNotice v-if="error" tone="error">
      {{ error }}
    </DawNotice>
  </section>
</template>
