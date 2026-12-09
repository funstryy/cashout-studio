<script setup lang="ts">
/**
 * The instrument editor for a rack channel.
 *
 * Every control writes the channel's `instrument` state, which the native
 * render reads (backend/app/rack_render.py -> rackSynth/instrumentParam). The
 * preset row stores that same state in the project-independent preset store,
 * so a patch can be reused across projects.
 */
import { computed, onMounted, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import { FILTER_NAMES, WAVEFORM_NAMES, applyInstrumentPreset, channelInstrument, normalizeInstrument } from '../../audio/instrumentModel'
import type { NativeInstrumentState, RackChannel } from '../../audio/timelineTypes'
import * as presetsApi from '../../api/presets'
import type { Preset } from '../../api/presets'
import DawButton from '../shared/daw/DawButton.vue'
import DawField from '../shared/daw/DawField.vue'
import DawNotice from '../shared/daw/DawNotice.vue'
import DawSelect from '../shared/daw/DawSelect.vue'

const props = defineProps<{ channel: RackChannel }>()
const emit = defineEmits<{ change: [] }>()
const { t } = useI18n()

const state = computed(() => channelInstrument(props.channel))
const presets = ref<Preset[]>([])
const presetName = ref('')
const selectedPreset = ref('')
const error = ref('')

type NumericField = Exclude<keyof NativeInstrumentState, 'kind'>

function setField(field: NumericField, raw: string | number): void {
  props.channel.instrument = normalizeInstrument({ ...channelInstrument(props.channel), [field]: Number(raw) })
  emit('change')
}

function setKind(kind: string): void {
  props.channel.instrument = normalizeInstrument({ ...channelInstrument(props.channel), kind })
  emit('change')
}

async function refresh(): Promise<void> {
  try {
    presets.value = await presetsApi.listPresets('instrument')
    if (!presets.value.some((preset) => preset.id === selectedPreset.value)) {
      selectedPreset.value = presets.value[0]?.id ?? ''
    }
  } catch (e) {
    error.value = e instanceof Error ? e.message : String(e)
  }
}

async function savePreset(): Promise<void> {
  const name = presetName.value.trim()
  if (!name) return
  try {
    const saved = await presetsApi.savePreset(name, 'instrument', channelInstrument(props.channel))
    selectedPreset.value = saved.id
    presetName.value = ''
    await refresh()
  } catch (e) {
    error.value = e instanceof Error ? e.message : String(e)
  }
}

function loadPreset(): void {
  const preset = presets.value.find((entry) => entry.id === selectedPreset.value)
  if (!preset) return
  applyInstrumentPreset(props.channel, preset.state)
  emit('change')
}

async function renamePreset(): Promise<void> {
  const preset = presets.value.find((entry) => entry.id === selectedPreset.value)
  if (!preset) return
  const name = window.prompt(t('instrument.presetName'), preset.name)
  if (!name || !name.trim()) return
  await presetsApi.renamePreset(preset.id, name.trim())
  await refresh()
}

async function deletePreset(): Promise<void> {
  if (!selectedPreset.value) return
  await presetsApi.deletePreset(selectedPreset.value)
  selectedPreset.value = ''
  await refresh()
}

onMounted(refresh)

const FIELDS = computed(() => {
  if (state.value.kind === 'synth') {
    return [
      { key: 'attack' as const, label: t('instrument.attack'), min: 0.0005, max: 10, step: 0.005 },
      { key: 'decay' as const, label: t('instrument.decay'), min: 0.0005, max: 10, step: 0.005 },
      { key: 'sustain' as const, label: t('instrument.sustain'), min: 0, max: 1, step: 0.01 },
      { key: 'release' as const, label: t('instrument.release'), min: 0.0005, max: 10, step: 0.005 },
      { key: 'cutoff' as const, label: t('instrument.cutoff'), min: 20, max: 20000, step: 10 },
      { key: 'resonance' as const, label: t('instrument.resonance'), min: 0, max: 1, step: 0.01 },
      { key: 'detuneCents' as const, label: t('instrument.detune'), min: 0, max: 100, step: 1 },
      { key: 'gain' as const, label: t('instrument.gain'), min: 0, max: 2, step: 0.01 },
    ]
  }
  return [
    { key: 'gain' as const, label: t('instrument.gain'), min: 0, max: 2, step: 0.01 },
    { key: 'pitchSemitones' as const, label: t('instrument.pitch'), min: -48, max: 48, step: 1 },
  ]
})

const kindOptions = computed(() => [
  { value: 'sampler', label: t('instrument.sampler') },
  { value: 'synth', label: t('instrument.synth') },
])
const waveformOptions = computed(() => WAVEFORM_NAMES.map((name, index) => ({ value: String(index), label: name })))
const filterOptions = computed(() => FILTER_NAMES.map((name, index) => ({ value: String(index), label: name })))
const presetOptions = computed(() => presets.value.map((preset) => ({ value: preset.id, label: preset.name })))
</script>

<template>
  <section class="card">
    <div class="rack-strip flex flex-wrap items-center gap-1 px-2 py-1 text-[10px] text-text-dim">
      <span class="engraved text-[9px] uppercase tracking-wider text-text-faint">{{ t('instrument.title') }}</span>
      <DawSelect :model-value="state.kind" :options="kindOptions" @update:model-value="setKind" />

      <template v-if="state.kind === 'synth'">
        <DawSelect
          :model-value="String(state.waveform)"
          :options="waveformOptions"
          @update:model-value="setField('waveform', $event)"
        />
        <DawSelect
          :model-value="String(state.filterType)"
          :options="filterOptions"
          @update:model-value="setField('filterType', $event)"
        />
        <label class="flex items-center gap-1">
          {{ t('instrument.octave') }}
          <input
            :value="state.octave"
            type="number" min="-4" max="4" step="1"
            class="well w-10 px-1 py-0.5 text-[10px] text-text"
            @change="setField('octave', ($event.target as HTMLInputElement).value)"
          />
        </label>
      </template>
    </div>

    <div class="space-y-1.5 p-2">
      <div class="grid grid-cols-2 gap-x-2 gap-y-1 sm:grid-cols-4">
        <DawField v-for="field in FIELDS" :key="field.key" :label="field.label">
          <template #value>
            <span class="readout-dim">{{ Number(state[field.key] ?? 0).toFixed(2) }}</span>
          </template>
          <input
            :value="state[field.key]"
            type="range" :min="field.min" :max="field.max" :step="field.step"
            class="w-full"
            @input="setField(field.key, ($event.target as HTMLInputElement).value)"
          />
        </DawField>
      </div>

      <div class="flex flex-wrap items-center gap-1 border-t border-border pt-1.5 text-[10px]">
        <input
          v-model="presetName"
          type="text"
          :placeholder="t('instrument.presetName')"
          class="well min-w-24 flex-1 px-1 py-0.5 text-[10px] text-text"
        />
        <DawButton class="h-5 px-1.5 text-[10px]" :disabled="!presetName.trim()" @click="savePreset">
          {{ t('instrument.savePreset') }}
        </DawButton>
        <DawSelect v-model="selectedPreset" class="max-w-32" :options="presetOptions" />
        <DawButton class="h-5 px-1.5 text-[10px]" :disabled="!selectedPreset" @click="loadPreset">{{ t('instrument.loadPreset') }}</DawButton>
        <DawButton class="h-5 px-1.5 text-[10px]" :disabled="!selectedPreset" @click="renamePreset">{{ t('instrument.renamePreset') }}</DawButton>
        <DawButton variant="danger" class="h-5 px-1.5 text-[10px]" :disabled="!selectedPreset" @click="deletePreset">{{ t('instrument.deletePreset') }}</DawButton>
      </div>
      <DawNotice v-if="error" tone="error">{{ error }}</DawNotice>
    </div>
  </section>
</template>
