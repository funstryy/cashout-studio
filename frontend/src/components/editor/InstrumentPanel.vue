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
</script>

<template>
  <section class="space-y-1.5 rounded border border-border bg-panel-2/40 p-2">
    <div class="flex flex-wrap items-center gap-1 text-[10px] text-text-dim">
      <span class="engraved text-[9px] uppercase tracking-wider text-text-faint">{{ t('instrument.title') }}</span>
      <select
        :value="state.kind"
        class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
        @change="setKind(($event.target as HTMLSelectElement).value)"
      >
        <option value="sampler">{{ t('instrument.sampler') }}</option>
        <option value="synth">{{ t('instrument.synth') }}</option>
      </select>

      <template v-if="state.kind === 'synth'">
        <select
          :value="state.waveform"
          class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
          @change="setField('waveform', ($event.target as HTMLSelectElement).value)"
        >
          <option v-for="(name, index) in WAVEFORM_NAMES" :key="name" :value="index">{{ name }}</option>
        </select>
        <select
          :value="state.filterType"
          class="rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
          @change="setField('filterType', ($event.target as HTMLSelectElement).value)"
        >
          <option v-for="(name, index) in FILTER_NAMES" :key="name" :value="index">{{ name }}</option>
        </select>
        <label class="flex items-center gap-1">
          {{ t('instrument.octave') }}
          <input
            :value="state.octave"
            type="number" min="-4" max="4" step="1"
            class="w-10 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
            @change="setField('octave', ($event.target as HTMLInputElement).value)"
          />
        </label>
      </template>
    </div>

    <div class="grid grid-cols-2 gap-x-2 gap-y-1 sm:grid-cols-4">
      <label v-for="field in FIELDS" :key="field.key" class="text-[9px] text-text-dim">
        <span class="flex justify-between">
          <span>{{ field.label }}</span>
          <span class="tabular-nums text-text-faint">{{ Number(state[field.key] ?? 0).toFixed(2) }}</span>
        </span>
        <input
          :value="state[field.key]"
          type="range" :min="field.min" :max="field.max" :step="field.step"
          class="w-full"
          @input="setField(field.key, ($event.target as HTMLInputElement).value)"
        />
      </label>
    </div>

    <div class="flex flex-wrap items-center gap-1 border-t border-border pt-1.5 text-[10px]">
      <input
        v-model="presetName"
        type="text"
        :placeholder="t('instrument.presetName')"
        class="min-w-24 flex-1 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
      />
      <button type="button" class="key h-5 px-1.5 text-[10px]" :disabled="!presetName.trim()" @click="savePreset">
        {{ t('instrument.savePreset') }}
      </button>
      <select v-model="selectedPreset" class="max-w-32 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text">
        <option v-for="preset in presets" :key="preset.id" :value="preset.id">{{ preset.name }}</option>
      </select>
      <button type="button" class="key h-5 px-1.5 text-[10px]" :disabled="!selectedPreset" @click="loadPreset">{{ t('instrument.loadPreset') }}</button>
      <button type="button" class="key h-5 px-1.5 text-[10px]" :disabled="!selectedPreset" @click="renamePreset">{{ t('instrument.renamePreset') }}</button>
      <button type="button" class="key h-5 px-1.5 text-[10px] text-status-failed" :disabled="!selectedPreset" @click="deletePreset">{{ t('instrument.deletePreset') }}</button>
    </div>
    <p v-if="error" class="text-[10px] text-status-failed">{{ error }}</p>
  </section>
</template>
