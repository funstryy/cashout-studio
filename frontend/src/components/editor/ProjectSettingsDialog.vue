<script setup lang="ts">
/**
 * Project settings.
 *
 * The document-level values a project owns: its name, tempo, loop region,
 * master level and timeline zoom. They were each reachable from a different
 * corner of the workspace (transport, ruler, mixer, playlist toolbar); this
 * gathers them in one rack unit without introducing any state that does not
 * already exist in the project model.
 *
 * Purely presentational: every edit is emitted, and the workspace writes it
 * to the store so the undo snapshot stays in one place.
 */
import { computed } from 'vue'
import { useI18n } from 'vue-i18n'
import type { MasterSettings } from '../../audio/mixerEngine'
import type { LoopRegion } from '../../audio/timelineTypes'
import DawButton from '../shared/daw/DawButton.vue'
import DawDialog from '../shared/daw/DawDialog.vue'
import DawField from '../shared/daw/DawField.vue'
import DawToggle from '../shared/daw/DawToggle.vue'

const props = defineProps<{
  name: string
  bpm: number
  loop: LoopRegion
  master: MasterSettings
  zoom: number
  trackCount: number
  schemaVersion: number
}>()

const emit = defineEmits<{
  close: []
  'update:name': [value: string]
  'update:bpm': [value: number]
  'update:loop': [value: LoopRegion]
  'update:master': [value: MasterSettings]
  'update:zoom': [value: number]
}>()

const { t } = useI18n()

function setLoop(patch: Partial<LoopRegion>): void {
  emit('update:loop', { ...props.loop, ...patch })
}

function setMasterVolume(value: number): void {
  emit('update:master', { ...props.master, volume: value })
}

const masterDb = computed(() =>
  props.master.volume <= 0.0001 ? '−∞' : (20 * Math.log10(props.master.volume)).toFixed(1),
)
</script>

<template>
  <DawDialog
    :title="t('projectSettings.title')"
    :subtitle="t('projectSettings.subtitle')"
    width="30rem"
    @close="emit('close')"
  >
    <div class="space-y-1">
      <DawField :label="t('projectSettings.name')">
        <input
          :value="name"
          type="text"
          class="well w-full px-2 py-1 text-text"
          @input="emit('update:name', ($event.target as HTMLInputElement).value)"
        />
      </DawField>

      <DawField :label="t('projectSettings.tempo')">
        <input
          :value="bpm"
          type="number" min="20" max="300" step="1"
          class="well w-24 px-2 py-1 tabular-nums text-text"
          @change="emit('update:bpm', Number(($event.target as HTMLInputElement).value))"
        />
      </DawField>

      <DawField :label="t('projectSettings.loop')">
        <template #value>
          <DawToggle
            :model-value="loop.enabled"
            :label="loop.enabled ? t('projectSettings.loopOn') : t('projectSettings.loopOff')"
            @update:model-value="setLoop({ enabled: $event })"
          />
        </template>
        <div class="flex items-center gap-2">
          <label class="flex items-center gap-1 text-[10px] text-text-dim">
            {{ t('editor.loopStart') }}
            <input
              :value="loop.startSec"
              type="number" min="0" step="0.5"
              class="well w-20 px-1 py-0.5 tabular-nums text-text"
              :disabled="!loop.enabled"
              @change="setLoop({ startSec: Math.max(0, Number(($event.target as HTMLInputElement).value)) })"
            />
          </label>
          <label class="flex items-center gap-1 text-[10px] text-text-dim">
            {{ t('editor.loopEnd') }}
            <input
              :value="loop.endSec"
              type="number" min="0" step="0.5"
              class="well w-20 px-1 py-0.5 tabular-nums text-text"
              :disabled="!loop.enabled"
              @change="setLoop({ endSec: Math.max(0, Number(($event.target as HTMLInputElement).value)) })"
            />
          </label>
        </div>
      </DawField>

      <DawField :label="t('projectSettings.master')">
        <template #value><span class="readout-dim">{{ masterDb }} dB</span></template>
        <input
          :value="master.volume"
          type="range" min="0" max="1.5" step="0.01"
          class="w-full"
          @input="setMasterVolume(Number(($event.target as HTMLInputElement).value))"
        />
      </DawField>

      <DawField :label="t('projectSettings.zoom')">
        <template #value><span class="readout-dim">{{ Math.round(zoom) }} px/s</span></template>
        <input
          :value="zoom"
          type="range" min="10" max="200" step="1"
          class="w-full"
          @input="emit('update:zoom', Number(($event.target as HTMLInputElement).value))"
        />
      </DawField>
    </div>

    <div class="divider-engraved mt-2 flex items-center justify-between pt-2 text-[10px] text-text-faint">
      <span>{{ t('projectSettings.tracks', { n: trackCount }) }}</span>
      <span class="readout-dim">{{ t('projectSettings.version', { n: schemaVersion }) }}</span>
    </div>

    <template #footer>
      <DawButton variant="primary" @click="emit('close')">{{ t('projectSettings.done') }}</DawButton>
    </template>
  </DawDialog>
</template>
