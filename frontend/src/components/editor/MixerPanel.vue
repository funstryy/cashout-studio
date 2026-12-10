<script setup lang="ts">
/**
 * FL Studio-style Console Mixer + 10-Slot FX Rack + Live Parametric EQ.
 */
import { computed, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import { lanePlugins } from '../../audio/timelineTypes'
import type { TimelineLane } from '../../audio/timelineTypes'
import type { ChannelSettings, MasterSettings } from '../../audio/mixerEngine'
import { EFFECTS, EFFECT_ORDER, newEffect } from '../../audio/customEffects'
import type { EffectKind, EffectNode } from '../../audio/customEffects'
import DawKnob from '../shared/daw/DawKnob.vue'
import DawSelect from '../shared/daw/DawSelect.vue'

const props = defineProps<{
  lanes: TimelineLane[]
  master: MasterSettings
  laneLevels: { peak: number; clipping: boolean }[]
  masterLevel: { peak: number; clipping: boolean }
  selected: number | null
}>()

const emit = defineEmits<{
  select: [index: number | null]
  updateLane: [payload: { index: number; settings: ChannelSettings }]
  updateMaster: [settings: MasterSettings]
  openPlugins: [payload: { laneIndex: number; pluginPath?: string }]
  updateInserts: [payload: { index: number; inserts: EffectNode[] }]
  sidechain: [payload: { slot: number; source: number }]
  addTrack: []
}>()

const { t } = useI18n()

const editingInsert = ref<string | null>(null)
const SLOT_COUNT = 10

const selectedLane = computed(() =>
  props.selected == null ? null : props.lanes[props.selected] ?? null,
)

const activeLevel = computed(() =>
  props.selected == null ? props.masterLevel : (props.laneLevels[props.selected] ?? { peak: 0, clipping: false }),
)

const activeChannelDsp = computed(() =>
  selectedLane.value ? selectedLane.value.settings : props.master,
)

function faderToGain(position: number): number {
  return Math.pow(position, 2) * 1.5
}
function gainToFader(gain: number): number {
  return Math.sqrt(Math.max(0, Math.min(1.5, gain)) / 1.5)
}

function dbLabel(gain: number): string {
  if (gain <= 0.0001) return '−∞'
  const db = 20 * Math.log10(gain)
  return `${db > 0 ? '+' : ''}${db.toFixed(1)}`
}

function panLabel(pan: number): string {
  if (Math.abs(pan) < 0.02) return 'C'
  const pct = Math.round(Math.abs(pan) * 100)
  return pan < 0 ? `L${pct}` : `R${pct}`
}

function setLaneVolume(index: number, position: number) {
  const lane = props.lanes[index]
  if (!lane) return
  emit('updateLane', { index, settings: { ...lane.settings, volume: faderToGain(position) } })
}

function setLanePan(index: number, pan: number) {
  const lane = props.lanes[index]
  if (!lane) return
  emit('updateLane', { index, settings: { ...lane.settings, pan } })
}

function toggle(index: number, key: 'muted' | 'solo') {
  const lane = props.lanes[index]
  if (!lane) return
  emit('updateLane', { index, settings: { ...lane.settings, [key]: !lane.settings[key] } })
}

function setMasterVolume(position: number) {
  emit('updateMaster', { ...props.master, volume: faderToGain(position) })
}

function meterHeight(peak: number): number {
  return Math.min(100, Math.pow(Math.max(0, peak), 0.6) * 100)
}

function updateEq(band: 'low' | 'mid' | 'high', val: number) {
  if (props.selected == null) {
    emit('updateMaster', { ...props.master, eq: { ...props.master.eq, [band]: val } })
    return
  }
  const lane = props.lanes[props.selected]
  if (!lane) return
  emit('updateLane', {
    index: props.selected,
    settings: { ...lane.settings, eq: { ...lane.settings.eq, [band]: val } },
  })
}

function resetEq() {
  if (props.selected == null) {
    emit('updateMaster', { ...props.master, eq: { low: 0, mid: 0, high: 0 } })
    return
  }
  const lane = props.lanes[props.selected]
  if (!lane) return
  emit('updateLane', {
    index: props.selected,
    settings: { ...lane.settings, eq: { low: 0, mid: 0, high: 0 } },
  })
}

function updateComp(field: 'threshold' | 'ratio', val: number) {
  if (props.selected == null) {
    emit('updateMaster', { ...props.master, comp: { ...props.master.comp, [field]: val } })
    return
  }
  const lane = props.lanes[props.selected]
  if (!lane) return
  emit('updateLane', {
    index: props.selected,
    settings: { ...lane.settings, comp: { ...lane.settings.comp, [field]: val } },
  })
}

function updateReverb(mix: number) {
  if (props.selected == null) {
    emit('updateMaster', { ...props.master, reverb: { mix } })
    return
  }
  const lane = props.lanes[props.selected]
  if (!lane) return
  emit('updateLane', {
    index: props.selected,
    settings: { ...lane.settings, reverb: { mix } },
  })
}

/** Smooth SVG path for the built-in 3-band EQ curve (width 156, height 68). */
const eqCurvePath = computed(() => {
  const low = activeChannelDsp.value.eq?.low ?? 0
  const mid = activeChannelDsp.value.eq?.mid ?? 0
  const high = activeChannelDsp.value.eq?.high ?? 0
  const y0 = 34 - (low / 12) * 24
  const y1 = 34 - (mid / 12) * 24
  const y2 = 34 - (high / 12) * 24
  return `M 0 ${y0.toFixed(1)} C 26 ${y0.toFixed(1)}, 52 ${y1.toFixed(1)}, 78 ${y1.toFixed(1)} C 104 ${y1.toFixed(1)}, 130 ${y2.toFixed(1)}, 156 ${y2.toFixed(1)}`
})

// ───── 10-slot FX rack (Live Web Audio + Printed VSTs) ─────
const liveInserts = computed<EffectNode[]>(() => selectedLane.value?.liveInserts ?? [])
const printedVsts = computed(() => (selectedLane.value ? lanePlugins(selectedLane.value) : []))

function publish(inserts: EffectNode[]): void {
  if (props.selected == null) return
  emit('updateInserts', { index: props.selected, inserts })
}

function addInsert(kind: string): void {
  if (!kind) return
  const effect = newEffect(kind as EffectKind)
  editingInsert.value = effect.id
  publish([...liveInserts.value, effect])
}

function removeInsert(id: string): void {
  if (editingInsert.value === id) editingInsert.value = null
  publish(liveInserts.value.filter((effect) => effect.id !== id))
}

function toggleBypass(id: string): void {
  publish(liveInserts.value.map((effect) =>
    effect.id === id ? { ...effect, bypassed: !effect.bypassed } : effect,
  ))
}

function setParam(id: string, key: string, value: number): void {
  publish(liveInserts.value.map((effect) =>
    effect.id === id ? { ...effect, values: { ...effect.values, [key]: value } } : effect,
  ))
}

const editing = computed(() => liveInserts.value.find((effect) => effect.id === editingInsert.value) ?? null)

function sidechainOptions(upto: number): { value: string; label: string }[] {
  return [
    { value: '-1', label: 'SC' },
    ...props.lanes.slice(0, upto).map((_, index) => ({ value: String(index), label: String(index + 1) })),
  ]
}

function setSidechain(slot: number, value: string): void {
  emit('sidechain', { slot, source: Number(value) })
}

const rackSlots = computed(() => {
  const live = liveInserts.value
  const vst = printedVsts.value
  return Array.from({ length: SLOT_COUNT }, (_, idx) => {
    if (live[idx]) return { kind: 'live' as const, effect: live[idx] }
    const vstIdx = idx - live.length
    if (vstIdx >= 0 && vst[vstIdx]) return { kind: 'vst' as const, vst: vst[vstIdx] }
    return { kind: 'empty' as const }
  })
})

const DB_MARKS = [3, 0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 36]
</script>

<template>
  <section class="flex h-full select-none overflow-hidden bg-panel text-text">
    <!-- Left Console Strips (C Current Meter + M Master + Inserts 1..N) -->
    <div class="flex min-w-0 flex-1 overflow-x-auto bg-border">
      <!-- C (Current selected channel big dB scale & meter) -->
      <div class="flex w-[42px] shrink-0 flex-col border-r border-border bg-panel-2">
        <div class="flex h-5 items-center justify-center border-b border-border bg-panel-3 text-[10px] font-semibold text-text-dim">C</div>
        <div class="flex flex-1 gap-1 px-1 py-1.5">
          <div class="flex flex-1 flex-col justify-between text-right text-[7px] tabular-nums text-text-faint">
            <span v-for="(mark, i) in DB_MARKS" :key="i">{{ mark }}</span>
          </div>
          <div class="relative w-2.5 overflow-hidden rounded-[1px] border border-border bg-[#14171a]">
            <div
              class="fl-meter-fill absolute bottom-0 w-full transition-[height] duration-75"
              :class="activeLevel.clipping ? 'clipping' : ''"
              :style="{ height: `${meterHeight(activeLevel.peak)}%` }"
            ></div>
          </div>
        </div>
      </div>

      <!-- M (Master Strip) -->
      <div
        class="flex w-[48px] shrink-0 cursor-pointer flex-col border-r border-border transition-colors"
        :class="selected == null ? 'bg-panel-3 shadow-[inset_0_0_0_1px_rgba(118,224,66,0.45)]' : 'bg-panel hover:bg-panel-2'"
        @click="emit('select', null)"
      >
        <div class="flex h-5 items-center justify-center border-b border-border bg-panel-3 text-[10px] font-bold text-text">M</div>

        <!-- Vertical Label + Recessed Meter -->
        <div class="flex h-24 items-stretch justify-between gap-1 border-b border-border/70 px-1.5 py-1.5">
          <div class="flex items-end justify-center pb-0.5">
            <span class="fl-vertical-label text-[10px] font-medium text-text">{{ t('dawMixer.master') }}</span>
          </div>
          <div class="relative w-2.5 overflow-hidden rounded-[1px] border border-border bg-[#14171a]">
            <div
              class="fl-meter-fill absolute bottom-0 w-full transition-[height] duration-75"
              :class="masterLevel.clipping ? 'clipping' : ''"
              :style="{ height: `${meterHeight(masterLevel.peak)}%` }"
            ></div>
          </div>
        </div>

        <!-- Green LED + Knob -->
        <div class="flex flex-col items-center gap-1.5 border-b border-border/70 py-1.5">
          <span class="h-2.5 w-2.5 rounded-full border border-black/60 bg-[#76e042] shadow-[0_0_6px_rgba(118,224,66,0.75)]"></span>
          <DawKnob
            :model-value="master.reverb?.mix ?? 0"
            :min="0" :max="1" :step="0.01" :default-value="0"
            :size="24"
            accent="#76e042"
            title="Master Reverb Send"
            @update:model-value="updateReverb($event)"
          />
        </div>

        <!-- Tall Precision Fader -->
        <div class="relative flex flex-1 flex-col items-center justify-center py-2">
          <input
            :value="gainToFader(master.volume)"
            type="range" min="0" max="1" step="0.005"
            class="fl-fader fl-fader-master"
            :title="`${dbLabel(master.volume)} dB (double-click: 0 dB)`"
            @dblclick.stop="emit('updateMaster', { ...master, volume: 1 })"
            @input="setMasterVolume(Number(($event.target as HTMLInputElement).value))"
          />
        </div>

        <div class="flex h-5 items-center justify-center border-t border-border/70 text-[8px] tabular-nums text-text-dim">
          {{ dbLabel(master.volume) }}
        </div>
      </div>

      <!-- Insert Strips (Track 1..N) -->
      <div
        v-for="(lane, index) in lanes"
        :key="lane.id"
        class="flex w-[44px] shrink-0 cursor-pointer flex-col border-r border-border transition-colors"
        :class="selected === index ? 'bg-panel-3 shadow-[inset_0_0_0_1px_rgba(118,224,66,0.45)]' : 'bg-panel hover:bg-panel-2'"
        @click="emit('select', index)"
      >
        <!-- Track # + color bar -->
        <div
          class="relative flex h-5 items-center justify-center border-b border-border bg-panel-3 text-[10px] font-semibold tabular-nums text-text-dim"
        >
          <span class="absolute inset-x-0 top-0 h-[2px]" :style="{ background: lane.color ?? '#4ea8de' }"></span>
          {{ index + 1 }}
        </div>

        <!-- Vertical Name + Recessed Meter -->
        <div class="flex h-24 items-stretch justify-between gap-1 border-b border-border/70 px-1 py-1.5">
          <div class="flex min-w-0 flex-1 items-end justify-center overflow-hidden pb-0.5">
            <span class="fl-vertical-label truncate text-[10px] text-text-dim" :title="lane.name">
              {{ lane.name }}
            </span>
          </div>
          <div class="relative w-2 overflow-hidden rounded-[1px] border border-border bg-[#14171a]">
            <div
              class="fl-meter-fill absolute bottom-0 w-full transition-[height] duration-75"
              :class="laneLevels[index]?.clipping ? 'clipping' : ''"
              :style="{ height: `${meterHeight(laneLevels[index]?.peak ?? 0)}%` }"
            ></div>
          </div>
        </div>

        <!-- Green LED Mute/Enable + Rotary Pan Knob + Solo -->
        <div class="flex flex-col items-center gap-1 border-b border-border/70 py-1.5" @click.stop>
          <button
            type="button"
            class="h-2.5 w-2.5 rounded-full border border-black/70 transition-all"
            :class="!lane.settings.muted ? 'bg-[#76e042] shadow-[0_0_6px_rgba(118,224,66,0.75)]' : 'bg-[#202428]'"
            :title="lane.settings.muted ? 'Unmute' : 'Mute'"
            @click="toggle(index, 'muted')"
          ></button>
          <DawKnob
            :model-value="lane.settings.pan"
            :min="-1" :max="1" :step="0.02" :default-value="0"
            bipolar
            :size="24"
            accent="#4ea8de"
            :title="`${t('dawMixer.pan')}: ${panLabel(lane.settings.pan)}`"
            @update:model-value="setLanePan(index, $event)"
          />
          <button
            type="button"
            class="rounded px-1 text-[8px] font-bold leading-tight transition-colors"
            :class="lane.settings.solo ? 'bg-[#4ea8de] text-[#14171a]' : 'text-text-faint hover:text-text'"
            title="Solo"
            @click="toggle(index, 'solo')"
          >S</button>
        </div>

        <!-- Tall Precision Fader -->
        <div class="relative flex flex-1 flex-col items-center justify-center py-2" @click.stop>
          <input
            :value="gainToFader(lane.settings.volume)"
            type="range" min="0" max="1" step="0.005"
            class="fl-fader"
            :title="`${dbLabel(lane.settings.volume)} dB (double-click: 0 dB)`"
            @dblclick.stop="emit('updateLane', { index, settings: { ...lane.settings, volume: 1 } })"
            @input="setLaneVolume(index, Number(($event.target as HTMLInputElement).value))"
          />
        </div>

        <div class="flex h-5 items-center justify-center border-t border-border/70 text-[8px] tabular-nums text-text-faint">
          {{ dbLabel(lane.settings.volume) }}
        </div>
      </div>

      <!-- "+" Add Mixer Insert / Track -->
      <button
        type="button"
        class="flex w-8 shrink-0 items-center justify-center bg-panel/60 text-sm font-bold text-text-faint transition-colors hover:bg-panel-2 hover:text-text"
        title="Add Track / Insert"
        @click="emit('addTrack')"
      >+</button>
    </div>

    <!-- Right-Side FL Studio Rack: "Mixer - <Channel>" (10 FX Slots + Live EQ Curve + Out) -->
    <aside class="flex w-[320px] shrink-0 flex-col border-l border-border bg-panel-2">
      <!-- Rack Title Bar -->
      <div class="flex h-6 shrink-0 items-center justify-between border-b border-border bg-panel-3 px-2.5">
        <span class="truncate text-[11px] font-semibold text-text">
          Mixer - {{ selectedLane ? selectedLane.name : t('dawMixer.master') }}
        </span>
        <DawSelect
          v-if="selected != null"
          class="min-w-0"
          :model-value="''"
          :options="[
            { value: '', label: '+ FX' },
            ...EFFECT_ORDER.map((kind) => ({ value: kind, label: EFFECTS[kind].label })),
          ]"
          :title="t('dawMixer.addLive')"
          @update:model-value="(kind: string) => { if (kind) addInsert(kind) }"
        />
      </div>

      <!-- Audio Input Row -->
      <div class="flex h-6 shrink-0 items-center justify-between border-b border-border bg-[#202429] px-2 text-[10px] text-text-dim">
        <span class="text-text-faint">IN</span>
        <span class="truncate font-medium">(none)</span>
        <span class="text-text-faint">▾</span>
      </div>

      <!-- 10 Effect Slots -->
      <div class="min-h-0 flex-1 overflow-y-auto border-b border-border bg-panel">
        <div
          v-for="(slot, idx) in rackSlots"
          :key="idx"
          class="group flex h-6 items-center gap-1.5 border-b border-border/60 px-2 text-[10px] transition-colors hover:bg-panel-2"
        >
          <template v-if="slot.kind === 'live'">
            <button
              type="button"
              class="min-w-0 flex-1 truncate text-left font-medium"
              :class="editingInsert === slot.effect.id ? 'text-[#76e042]' : 'text-text'"
              @click="editingInsert = editingInsert === slot.effect.id ? null : slot.effect.id"
            >
              ▾ {{ EFFECTS[slot.effect.kind].label }}
            </button>
            <DawSelect
              class="w-10 shrink-0 px-0.5 py-0 text-[9px]"
              :model-value="String(selectedLane?.sidechains?.[String(idx)] ?? -1)"
              :options="sidechainOptions(selected ?? 0)"
              :title="t('dawMixer.sidechain')"
              @update:model-value="(value: string) => setSidechain(idx, value)"
            />
            <button
              type="button"
              class="h-2.5 w-2.5 shrink-0 rounded-full border border-black/70"
              :class="!slot.effect.bypassed ? 'bg-[#76e042] shadow-[0_0_5px_rgba(118,224,66,0.7)]' : 'bg-[#202428]'"
              :title="t('dawMixer.bypass')"
              @click="toggleBypass(slot.effect.id)"
            ></button>
            <button
              type="button"
              class="px-0.5 text-[9px] text-text-faint opacity-0 hover:text-status-failed group-hover:opacity-100"
              @click="removeInsert(slot.effect.id)"
            >✕</button>
          </template>

          <template v-else-if="slot.kind === 'vst'">
            <button
              type="button"
              class="min-w-0 flex-1 truncate text-left font-medium text-accent2"
              @click="selected != null && emit('openPlugins', { laneIndex: selected, pluginPath: slot.vst.path })"
            >
              ▾ {{ slot.vst.name }}
            </button>
            <span class="h-2.5 w-2.5 shrink-0 rounded-full border border-black/70 bg-[#76e042]"></span>
          </template>

          <template v-else>
            <button
              type="button"
              class="min-w-0 flex-1 truncate text-left text-text-faint hover:text-text-dim"
              :disabled="selected == null"
              @click="selected != null && emit('openPlugins', { laneIndex: selected })"
            >
              ▸ Slot {{ idx + 1 }}
            </button>
            <span class="h-2.5 w-2.5 shrink-0 rounded-full border border-black/50 bg-[#202428]"></span>
          </template>
        </div>

        <!-- Inline live insert parameter editor if a slot is clicked -->
        <div v-if="editing" class="space-y-1 border-b border-border bg-panel-2 p-2">
          <p class="text-[9px] font-semibold uppercase tracking-wider text-[#76e042]">{{ EFFECTS[editing.kind].label }}</p>
          <label v-for="param in EFFECTS[editing.kind].params" :key="param.key" class="block">
            <span class="flex justify-between text-[9px] text-text-dim">
              <span>{{ param.label }}</span>
              <span class="tabular-nums">{{ Math.round((editing.values[param.key] ?? 0) * 100) / 100 }}{{ param.unit ?? '' }}</span>
            </span>
            <input
              type="range"
              :min="param.min" :max="param.max" :step="param.step"
              :value="editing.values[param.key]"
              class="w-full"
              @input="setParam(editing.id, param.key, Number(($event.target as HTMLInputElement).value))"
            />
          </label>
        </div>
      </div>

      <!-- Built-in FL Studio Equalizer + Dynamics -->
      <div class="shrink-0 bg-panel-2 p-2">
        <div class="flex items-stretch gap-2">
          <!-- Interactive EQ Frequency Curve -->
          <div class="relative flex-1 overflow-hidden rounded-[2px] border border-border bg-[#20252b] p-1">
            <svg viewBox="0 0 156 68" class="h-[68px] w-full">
              <line x1="0" y1="34" x2="156" y2="34" stroke="rgba(255,255,255,0.14)" stroke-width="1" />
              <line x1="52" y1="0" x2="52" y2="68" stroke="rgba(255,255,255,0.07)" stroke-width="1" />
              <line x1="104" y1="0" x2="104" y2="68" stroke="rgba(255,255,255,0.07)" stroke-width="1" />
              <path :d="eqCurvePath" fill="none" stroke="#e6e9ed" stroke-width="2" stroke-linecap="round" />
            </svg>
            <div class="mt-0.5 flex items-center justify-between px-0.5 text-[8px] text-text-faint">
              <span>Equalizer</span>
              <button type="button" class="hover:text-text" @click="resetEq">Reset</button>
            </div>
          </div>

          <!-- 3 Vertical EQ Band Sliders -->
          <div class="flex items-center gap-1.5 px-1">
            <div v-for="band in (['low', 'mid', 'high'] as const)" :key="band" class="flex flex-col items-center gap-0.5">
              <input
                type="range" min="-12" max="12" step="0.5"
                :value="activeChannelDsp.eq?.[band] ?? 0"
                class="fl-eq-fader"
                :title="`${band.toUpperCase()}: ${(activeChannelDsp.eq?.[band] ?? 0).toFixed(1)} dB`"
                @dblclick="updateEq(band, 0)"
                @input="updateEq(band, Number(($event.target as HTMLInputElement).value))"
              />
              <span class="text-[7px] font-bold uppercase text-text-faint">{{ band[0] }}</span>
            </div>
          </div>
        </div>

        <!-- Compressor + Reverb Send row -->
        <div class="mt-1.5 flex items-center justify-around border-t border-border/70 pt-1.5">
          <DawKnob
            :model-value="activeChannelDsp.comp?.threshold ?? -24"
            :min="-60" :max="0" :step="1" :default-value="-24"
            :size="24" accent="#f5b942" label="Thresh"
            :value-text="`${Math.round(activeChannelDsp.comp?.threshold ?? -24)}dB`"
            @update:model-value="updateComp('threshold', $event)"
          />
          <DawKnob
            :model-value="activeChannelDsp.comp?.ratio ?? 1"
            :min="1" :max="20" :step="0.5" :default-value="1"
            :size="24" accent="#f5b942" label="Ratio"
            :value-text="`${(activeChannelDsp.comp?.ratio ?? 1).toFixed(1)}:1`"
            @update:model-value="updateComp('ratio', $event)"
          />
          <DawKnob
            :model-value="activeChannelDsp.reverb?.mix ?? 0"
            :min="0" :max="1" :step="0.01" :default-value="0"
            :size="24" accent="#76e042" label="Reverb"
            :value-text="`${Math.round((activeChannelDsp.reverb?.mix ?? 0) * 100)}%`"
            @update:model-value="updateReverb($event)"
          />
        </div>
      </div>

      <!-- Audio Output Row -->
      <div class="flex h-6 shrink-0 items-center justify-between border-t border-border bg-[#202429] px-2 text-[10px] text-text-dim">
        <span class="text-text-faint">OUT</span>
        <span class="font-medium">Out 1 - Out 2</span>
        <span class="text-text-faint">▾</span>
      </div>
    </aside>
  </section>
</template>

<style scoped>
.fl-vertical-label {
  writing-mode: vertical-rl;
  transform: rotate(180deg);
  max-height: 82px;
}

.fl-fader {
  writing-mode: vertical-lr;
  direction: rtl;
  width: 22px;
  height: 108px;
  padding: 0;
  background:
    linear-gradient(90deg,
      transparent 0 9px,
      #14171a 9px 13px,
      transparent 13px 100%);
  border: 0;
  border-radius: 0;
  box-shadow: none;
}

.fl-fader::-webkit-slider-thumb {
  width: 16px;
  height: 11px;
  border-radius: 2px;
  border: 1px solid #171a1e;
  background: linear-gradient(180deg, #98a2ad 0%, #6f7782 46%, #454b52 54%, #616973 100%);
  box-shadow: 0 2px 4px rgba(0, 0, 0, 0.75);
}

.fl-fader-master::-webkit-slider-thumb {
  background: linear-gradient(180deg, #9cf06e 0%, #76e042 48%, #489423 55%, #65c935 100%);
}

.fl-eq-fader {
  writing-mode: vertical-lr;
  direction: rtl;
  width: 14px;
  height: 62px;
  padding: 0;
  background:
    linear-gradient(90deg,
      transparent 0 5px,
      #14171a 5px 8px,
      transparent 8px 100%);
  border: 0;
  border-radius: 0;
}

.fl-eq-fader::-webkit-slider-thumb {
  width: 12px;
  height: 8px;
  border-radius: 1px;
  border: 1px solid #171a1e;
  background: linear-gradient(180deg, #98a2ad 0%, #67707a 100%);
}

.fl-meter-fill {
  background: linear-gradient(to top,
    var(--color-meter-low) 0%,
    var(--color-meter-low) 70%,
    var(--color-meter-mid) 88%,
    var(--color-meter-clip) 100%);
}

.fl-meter-fill.clipping {
  background: var(--color-meter-clip);
}
</style>
