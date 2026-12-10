<script setup lang="ts">
/**
 * The mixer, laid out the way FL Studio's is.
 *
 * A row of vertical strips - master first, then one per track - and an
 * insert list for whichever strip is selected. That shape is not nostalgia:
 * a horizontal row of faders is how you compare levels at a glance, and
 * putting the effect slots in one shared column instead of on every strip is
 * what keeps thirty tracks on screen at once.
 *
 * The insert list shows what has actually been printed onto the track, which
 * is the honest version of an effect slot here: a VST is native code and the
 * timeline plays in the browser, so an insert is a render rather than a live
 * node. Clicking a slot reopens that plugin with the settings it was printed
 * with; the empty slot adds a new one.
 */
import { computed, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import { lanePlugins } from '../../audio/timelineTypes'
import type { TimelineLane } from '../../audio/timelineTypes'
import type { ChannelSettings, MasterSettings } from '../../audio/mixerEngine'
import { EFFECTS, EFFECT_ORDER, newEffect } from '../../audio/customEffects'
import type { EffectKind, EffectNode } from '../../audio/customEffects'
import DawButton from '../shared/daw/DawButton.vue'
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
}>()

const { t } = useI18n()

/** Which live insert's parameters are open in the editor below the list. */
const editingInsert = ref<string | null>(null)
/** Inspector tab on the right side of the mixer: built-in channel DSP vs FX slots. */
const inspectorTab = ref<'dsp' | 'inserts'>('dsp')

/** Six slots, like FL. Enough to read as a rack, few enough to fit. */
const SLOTS = 6

const selectedLane = computed(() =>
  props.selected == null ? null : props.lanes[props.selected] ?? null,
)

const slots = computed(() => {
  const applied = selectedLane.value ? lanePlugins(selectedLane.value) : []
  return Array.from({ length: Math.max(SLOTS, applied.length + 1) }, (_, index) => applied[index] ?? null)
})

/**
 * Fader position to gain.
 *
 * Deliberately not linear. A linear fader spends most of its travel in the
 * top 6 dB, where nothing useful happens, and crams every quiet setting into
 * the bottom centimetre. Squaring it puts unity around three-quarters up,
 * which is where a hand expects to find it.
 */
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

function panLabel(pan: number): string {
  if (Math.abs(pan) < 0.02) return 'C'
  const pct = Math.round(Math.abs(pan) * 100)
  return pan < 0 ? `L${pct}` : `R${pct}`
}

const activeChannelDsp = computed(() =>
  selectedLane.value ? selectedLane.value.settings : props.master,
)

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

function hasEq(eq?: { low: number; mid: number; high: number }): boolean {
  if (!eq) return false
  return Math.abs(eq.low) > 0.1 || Math.abs(eq.mid) > 0.1 || Math.abs(eq.high) > 0.1
}

/** Meter height as a percentage, on a curve that makes quiet signal visible.
 *  A linear meter looks dead until something is nearly clipping. */
function meterHeight(peak: number): number {
  return Math.min(100, Math.pow(Math.max(0, peak), 0.6) * 100)
}

// ───── live inserts ─────
//
// The printed VST slots above are native renders; these are Web Audio nodes
// and therefore audible while you edit. Both live on the same strip because
// a mixer is one place to look, but they are different mechanisms and the UI
// says so rather than pretending they are the same slot.

const liveInserts = computed<EffectNode[]>(() => selectedLane.value?.liveInserts ?? [])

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

function moveInsert(id: string, delta: number): void {
  const list = [...liveInserts.value]
  const from = list.findIndex((effect) => effect.id === id)
  const to = from + delta
  if (from === -1 || to < 0 || to >= list.length) return
  const [moved] = list.splice(from, 1)
  list.splice(to, 0, moved)
  publish(list)
}

function setParam(id: string, key: string, value: number): void {
  publish(liveInserts.value.map((effect) =>
    effect.id === id ? { ...effect, values: { ...effect.values, [key]: value } } : effect,
  ))
}

const editing = computed(() => liveInserts.value.find((effect) => effect.id === editingInsert.value) ?? null)

/** Sidechain sources: the strips before this one, numbered as on the desk. */
function sidechainOptions(upto: number): { value: string; label: string }[] {
  return [
    { value: '-1', label: 'SC' },
    ...props.lanes.slice(0, upto).map((_, index) => ({ value: String(index), label: String(index + 1) })),
  ]
}

function setSidechain(slot: number, value: string): void {
  emit('sidechain', { slot, source: Number(value) })
}

</script>

<template>
  <section class="overflow-hidden bg-panel">
    <div class="flex h-full">
      <!-- Console Strips -->
      <div class="flex min-w-0 flex-1 gap-px overflow-x-auto bg-border">
        <!-- Master strip -->
        <div
          class="flex w-[92px] shrink-0 cursor-pointer flex-col items-center gap-1.5 px-2 py-2 transition-colors"
          :class="selected == null ? 'bg-panel-3' : 'bg-panel hover:bg-panel-2'"
          @click="emit('select', null)"
        >
          <div class="h-1 w-full rounded-full bg-accent1"></div>
          <div class="flex w-full items-center justify-between">
            <span class="rounded bg-accent1/15 px-1 text-[9px] font-bold text-accent1">M</span>
            <span class="truncate text-[10px] font-semibold text-text">{{ t('dawMixer.master') }}</span>
          </div>

          <!-- Strip DSP badges -->
          <div class="flex w-full items-center justify-center gap-1">
            <span
              class="rounded px-1 text-[8px] font-semibold"
              :class="hasEq(master.eq) ? 'bg-accent2/20 text-accent2' : 'bg-bg/50 text-text-faint/50'"
            >EQ</span>
            <span
              class="rounded px-1 text-[8px] font-semibold"
              :class="(master.comp?.ratio ?? 1) > 1.05 ? 'bg-accent3/20 text-accent3' : 'bg-bg/50 text-text-faint/50'"
            >CMP</span>
            <span
              class="rounded px-1 text-[8px] font-semibold"
              :class="(master.reverb?.mix ?? 0) > 0.01 ? 'bg-accent1/20 text-accent1' : 'bg-bg/50 text-text-faint/50'"
            >REV</span>
          </div>

          <!-- Fader + dB Scale + Tri-Color Meter -->
          <div class="flex flex-1 items-stretch gap-1 py-0.5">
            <div class="flex flex-col justify-between py-1 text-right text-[7px] tabular-nums text-text-faint/75 select-none">
              <span>+3</span>
              <span>0</span>
              <span>-6</span>
              <span>-12</span>
              <span>-24</span>
              <span>-∞</span>
            </div>
            <input
              :value="gainToFader(master.volume)"
              type="range" min="0" max="1" step="0.005"
              class="mixer-fader"
              :title="`${dbLabel(master.volume)} dB (double-click: 0 dB)`"
              @dblclick.stop="emit('updateMaster', { ...master, volume: 1 })"
              @input="setMasterVolume(Number(($event.target as HTMLInputElement).value))"
            />
            <div class="mixer-meter relative h-28 w-2.5 overflow-hidden">
              <div
                class="mixer-meter-fill absolute bottom-0 w-full transition-[height] duration-75"
                :class="masterLevel.clipping ? 'clipping' : ''"
                :style="{ height: `${meterHeight(masterLevel.peak)}%` }"
              ></div>
            </div>
          </div>

          <span class="w-full rounded border border-border bg-bg/80 py-0.5 text-center text-[9px] font-semibold tabular-nums text-text">
            {{ dbLabel(master.volume) }} dB
          </span>
        </div>

        <!-- Track strips -->
        <div
          v-for="(lane, index) in lanes"
          :key="lane.id"
          class="flex w-[88px] shrink-0 cursor-pointer flex-col items-center gap-1.5 px-2 py-2 transition-colors"
          :class="selected === index ? 'bg-panel-3' : 'bg-panel hover:bg-panel-2'"
          @click="emit('select', index)"
        >
          <div
            class="h-1 w-full rounded-full"
            :style="{ background: lane.color ?? 'var(--color-accent2)' }"
          ></div>
          <div class="flex w-full items-center gap-1">
            <span class="shrink-0 text-[9px] font-bold tabular-nums text-text-faint">{{ String(index + 1).padStart(2, '0') }}</span>
            <span class="min-w-0 flex-1 truncate text-[10px] font-medium text-text" :title="lane.name">
              {{ lane.name }}
            </span>
          </div>

          <!-- Pan + numeric readout -->
          <div class="flex w-full items-center gap-1" @click.stop>
            <input
              :value="lane.settings.pan"
              type="range" min="-1" max="1" step="0.02"
              class="mixer-pan min-w-0 flex-1"
              :title="`${t('dawMixer.pan')} ${panLabel(lane.settings.pan)} (double-click: C)`"
              @dblclick.stop="setLanePan(index, 0)"
              @input="setLanePan(index, Number(($event.target as HTMLInputElement).value))"
            />
            <span class="w-5 shrink-0 text-right text-[8px] font-semibold tabular-nums text-accent2">
              {{ panLabel(lane.settings.pan) }}
            </span>
          </div>

          <!-- Strip DSP badges -->
          <div class="flex w-full items-center justify-center gap-1">
            <span
              class="rounded px-1 text-[8px] font-semibold"
              :class="hasEq(lane.settings.eq) ? 'bg-accent2/20 text-accent2' : 'bg-bg/50 text-text-faint/50'"
            >EQ</span>
            <span
              class="rounded px-1 text-[8px] font-semibold"
              :class="(lane.settings.comp?.ratio ?? 1) > 1.05 ? 'bg-accent3/20 text-accent3' : 'bg-bg/50 text-text-faint/50'"
            >CMP</span>
            <span
              class="rounded px-1 text-[8px] font-semibold"
              :class="(lane.settings.reverb?.mix ?? 0) > 0.01 ? 'bg-accent1/20 text-accent1' : 'bg-bg/50 text-text-faint/50'"
            >REV</span>
          </div>

          <!-- Fader + dB scale + Tri-Color Meter -->
          <div class="flex flex-1 items-stretch gap-1 py-0.5">
            <div class="flex flex-col justify-between py-1 text-right text-[7px] tabular-nums text-text-faint/75 select-none">
              <span>+3</span>
              <span>0</span>
              <span>-6</span>
              <span>-12</span>
              <span>-24</span>
              <span>-∞</span>
            </div>
            <input
              :value="gainToFader(lane.settings.volume)"
              type="range" min="0" max="1" step="0.005"
              class="mixer-fader"
              :title="`${dbLabel(lane.settings.volume)} dB (double-click: 0 dB)`"
              @click.stop
              @dblclick.stop="emit('updateLane', { index, settings: { ...lane.settings, volume: 1 } })"
              @input="setLaneVolume(index, Number(($event.target as HTMLInputElement).value))"
            />
            <div class="mixer-meter relative h-28 w-2.5 overflow-hidden">
              <div
                class="mixer-meter-fill absolute bottom-0 w-full transition-[height] duration-75"
                :class="laneLevels[index]?.clipping ? 'clipping' : ''"
                :style="{ height: `${meterHeight(laneLevels[index]?.peak ?? 0)}%` }"
              ></div>
            </div>
          </div>

          <div class="flex w-full gap-1">
            <DawButton
              size="xs"
              class="flex-1 px-0 font-semibold"
              :active="lane.settings.muted"
              accent="var(--color-status-failed)"
              @click.stop="toggle(index, 'muted')"
            >M</DawButton>
            <DawButton
              size="xs"
              class="flex-1 px-0 font-semibold"
              accent="var(--color-status-queued)"
              :active="lane.settings.solo"
              @click.stop="toggle(index, 'solo')"
            >S</DawButton>
          </div>
          <span class="w-full rounded border border-border bg-bg/80 py-0.5 text-center text-[9px] tabular-nums text-text-dim">
            {{ dbLabel(lane.settings.volume) }} dB
          </span>
        </div>
      </div>

      <!-- Right-side Channel Inspector (Channel DSP + Insert Rack) -->
      <div class="flex w-80 shrink-0 flex-col border-l border-border bg-panel-2/70">
        <!-- Selected channel header + tab bar -->
        <div class="flex items-center justify-between border-b border-border bg-panel-3/60 px-2.5 py-1.5">
          <span class="truncate text-[11px] font-semibold text-text">
            {{ selectedLane ? `${String((selected ?? 0) + 1).padStart(2, '0')} · ${selectedLane.name}` : t('dawMixer.master') }}
          </span>
          <div class="flex items-center gap-0.5 rounded bg-bg p-0.5">
            <DawButton size="xs" :active="inspectorTab === 'dsp'" @click="inspectorTab = 'dsp'">EQ / DYN</DawButton>
            <DawButton size="xs" :active="inspectorTab === 'inserts'" @click="inspectorTab = 'inserts'">{{ t('dawMixer.inserts') }}</DawButton>
          </div>
        </div>

        <!-- Tab 1: Built-in Channel DSP (3-Band EQ, Compressor, Reverb Send) -->
        <div v-if="inspectorTab === 'dsp'" class="min-h-0 flex-1 space-y-2.5 overflow-y-auto p-2.5">
          <!-- 3-Band EQ -->
          <div class="rounded border border-border bg-panel p-2">
            <div class="mb-1.5 flex items-center justify-between">
              <span class="text-[10px] font-semibold uppercase tracking-wider text-accent2">3-Band EQ</span>
              <DawButton variant="ghost" size="xs" @click="resetEq">Reset</DawButton>
            </div>
            <div class="space-y-1.5">
              <label v-for="band in (['low', 'mid', 'high'] as const)" :key="band" class="flex items-center gap-2">
                <span class="w-9 shrink-0 text-[10px] uppercase text-text-dim">{{ band }}</span>
                <input
                  type="range" min="-12" max="12" step="0.5"
                  :value="activeChannelDsp.eq?.[band] ?? 0"
                  class="min-w-0 flex-1"
                  @input="updateEq(band, Number(($event.target as HTMLInputElement).value))"
                />
                <span class="w-12 shrink-0 text-right text-[10px] tabular-nums text-text-dim">
                  {{ (activeChannelDsp.eq?.[band] ?? 0) > 0 ? '+' : '' }}{{ (activeChannelDsp.eq?.[band] ?? 0).toFixed(1) }} dB
                </span>
              </label>
            </div>
          </div>

          <!-- Compressor -->
          <div class="rounded border border-border bg-panel p-2">
            <span class="mb-1.5 block text-[10px] font-semibold uppercase tracking-wider text-accent3">Compressor</span>
            <div class="space-y-1.5">
              <label class="flex items-center gap-2">
                <span class="w-12 shrink-0 text-[10px] text-text-dim">Thresh</span>
                <input
                  type="range" min="-60" max="0" step="1"
                  :value="activeChannelDsp.comp?.threshold ?? -24"
                  class="min-w-0 flex-1"
                  @input="updateComp('threshold', Number(($event.target as HTMLInputElement).value))"
                />
                <span class="w-12 shrink-0 text-right text-[10px] tabular-nums text-text-dim">
                  {{ Math.round(activeChannelDsp.comp?.threshold ?? -24) }} dB
                </span>
              </label>
              <label class="flex items-center gap-2">
                <span class="w-12 shrink-0 text-[10px] text-text-dim">Ratio</span>
                <input
                  type="range" min="1" max="20" step="0.5"
                  :value="activeChannelDsp.comp?.ratio ?? 1"
                  class="min-w-0 flex-1"
                  @input="updateComp('ratio', Number(($event.target as HTMLInputElement).value))"
                />
                <span class="w-12 shrink-0 text-right text-[10px] tabular-nums text-text-dim">
                  {{ (activeChannelDsp.comp?.ratio ?? 1).toFixed(1) }}:1
                </span>
              </label>
            </div>
          </div>

          <!-- Reverb Send -->
          <div class="rounded border border-border bg-panel p-2">
            <span class="mb-1.5 block text-[10px] font-semibold uppercase tracking-wider text-accent1">Reverb Send</span>
            <label class="flex items-center gap-2">
              <span class="w-12 shrink-0 text-[10px] text-text-dim">Mix</span>
              <input
                type="range" min="0" max="1" step="0.01"
                :value="activeChannelDsp.reverb?.mix ?? 0"
                class="min-w-0 flex-1"
                @input="updateReverb(Number(($event.target as HTMLInputElement).value))"
              />
              <span class="w-12 shrink-0 text-right text-[10px] tabular-nums text-text-dim">
                {{ Math.round((activeChannelDsp.reverb?.mix ?? 0) * 100) }}%
              </span>
            </label>
          </div>
        </div>

        <!-- Tab 2: Printed VSTs & Live FX Inserts -->
        <div v-else class="min-h-0 flex-1 overflow-y-auto p-2.5">
          <p v-if="selected == null" class="text-[10px] leading-snug text-text-faint">
            {{ t('dawMixer.masterNoInserts') }}
          </p>

          <template v-else>
            <p class="mb-1.5 text-[10px] font-semibold uppercase tracking-wider text-text-faint">
              {{ t('dawMixer.inserts') }}
            </p>
            <ul class="space-y-1">
              <li v-for="(slot, index) in slots" :key="index">
                <DawButton
                  size="xs"
                  class="w-full justify-start gap-1.5"
                  :class="slot ? '' : 'border-dashed border-border text-text-faint'"
                  :active="Boolean(slot)"
                  @click="emit('openPlugins', { laneIndex: selected!, pluginPath: slot?.path })"
                >
                  <span class="w-4 shrink-0 text-[9px] tabular-nums opacity-50">{{ String(index + 1).padStart(2, '0') }}</span>
                  <span class="truncate">{{ slot ? slot.name : t('dawMixer.emptySlot') }}</span>
                </DawButton>
              </li>
            </ul>

            <p class="mt-2 text-[9px] leading-snug text-text-faint">
              {{ t('dawMixer.printedNote') }}
            </p>

            <div class="mt-3 border-t border-border pt-2">
              <div class="mb-1 flex items-center justify-between gap-1">
                <p class="text-[10px] font-semibold uppercase tracking-wider text-text-faint">
                  {{ t('dawMixer.liveInserts') }}
                </p>
                <DawSelect
                  class="min-w-0"
                  :model-value="''"
                  :options="[
                    { value: '', label: '+' },
                    ...EFFECT_ORDER.map((kind) => ({ value: kind, label: EFFECTS[kind].label })),
                  ]"
                  :title="t('dawMixer.addLive')"
                  @update:model-value="(kind: string) => { if (kind) addInsert(kind) }"
                />
              </div>

              <p v-if="!liveInserts.length" class="text-[9px] leading-snug text-text-faint">
                {{ t('dawMixer.liveEmpty') }}
              </p>

              <ul class="space-y-0.5">
                <li v-for="(effect, index) in liveInserts" :key="effect.id" class="flex items-center gap-0.5">
                  <DawButton
                    size="xs"
                    class="w-4 shrink-0 px-0"
                    :active="!effect.bypassed"
                    :title="t('dawMixer.bypass')"
                    @click="toggleBypass(effect.id)"
                  >●</DawButton>
                  <DawButton
                    size="xs"
                    class="min-w-0 flex-1 justify-start"
                    :active="editingInsert === effect.id"
                    @click="editingInsert = editingInsert === effect.id ? null : effect.id"
                  >
                    {{ index + 1 }}. {{ EFFECTS[effect.kind].label }}
                  </DawButton>
                  <DawSelect
                    class="w-11 shrink-0 px-0.5 py-0 text-[9px]"
                    :model-value="String(selectedLane?.sidechains?.[String(index)] ?? -1)"
                    :options="sidechainOptions(selected ?? 0)"
                    :title="t('dawMixer.sidechain')"
                    @update:model-value="(value: string) => setSidechain(index, value)"
                  />
                  <DawButton variant="ghost" size="xs" class="px-0.5 text-[8px]" @click="moveInsert(effect.id, -1)">▲</DawButton>
                  <DawButton variant="ghost" size="xs" class="px-0.5 text-[8px]" @click="moveInsert(effect.id, 1)">▼</DawButton>
                  <DawButton variant="danger" size="xs" class="px-0.5 text-[9px]" @click="removeInsert(effect.id)">✕</DawButton>
                </li>
              </ul>

              <div v-if="editing" class="mt-1.5 space-y-1 rounded border border-border bg-panel p-2">
                <p class="text-[9px] uppercase tracking-wider text-text-faint">{{ EFFECTS[editing.kind].blurb }}</p>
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
          </template>
        </div>
      </div>
    </div>
  </section>
</template>

<style scoped>
.mixer-fader {
  writing-mode: vertical-lr;
  direction: rtl;
  width: 24px;
  height: 112px;
  padding: 0;
  background:
    linear-gradient(90deg,
      transparent 0 9px,
      #23262c 9px 10px,
      #090a0d 10px 14px,
      rgba(255, 255, 255, 0.06) 14px 15px,
      transparent 15px 100%);
  border: 0;
  border-radius: 0;
  box-shadow: none;
}

.mixer-fader::-webkit-slider-thumb {
  width: 22px;
  height: 12px;
  border-radius: 2px;
  border: 1px solid #484d58;
  background: linear-gradient(180deg,
    #3d424d 0%, #2c3038 42%,
    #24e1c0 44%, #24e1c0 56%,
    #23262c 58%, #181a1f 100%);
  box-shadow: 0 2px 5px rgba(0, 0, 0, 0.7);
}

.mixer-meter {
  background: #090a0d;
  border: 1px solid #2a2d34;
  border-radius: 2px;
}

.mixer-meter-fill {
  background: linear-gradient(to top,
    var(--color-meter-low) 0%,
    var(--color-meter-low) 65%,
    var(--color-meter-mid) 85%,
    var(--color-meter-clip) 100%);
}

.mixer-meter-fill.clipping {
  background: var(--color-meter-clip);
}

.mixer-meter::after {
  content: '';
  position: absolute;
  inset: 0;
  pointer-events: none;
  background: repeating-linear-gradient(0deg, transparent 0 3px, rgba(14, 15, 18, 0.85) 3px 4px);
}

.mixer-pan {
  height: 4px;
}

.mixer-pan::-webkit-slider-thumb {
  width: 8px;
  height: 12px;
}
</style>
