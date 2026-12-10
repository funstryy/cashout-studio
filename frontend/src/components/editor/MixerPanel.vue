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
    <div class="flex">
      <!-- Strips -->
      <div class="flex min-w-0 flex-1 gap-px overflow-x-auto bg-border/60">
        <!-- Master, pinned first -->
        <div
          class="flex w-[70px] shrink-0 cursor-pointer flex-col items-center gap-1.5 px-1.5 py-2 transition-colors"
          :class="selected == null ? 'bg-panel-3' : 'bg-panel hover:bg-panel-2/70'"
          @click="emit('select', null)"
        >
          <div class="h-1 w-full rounded-full bg-accent1"></div>
          <div class="flex w-full items-center justify-between px-0.5">
            <span class="text-[9px] font-bold text-text-faint">M</span>
            <span class="truncate text-[10px] font-semibold text-accent1">{{ t('dawMixer.master') }}</span>
          </div>
          <div class="h-[5px] w-full"></div>
          <div class="flex flex-1 items-end gap-1.5">
            <input
              :value="gainToFader(master.volume)"
              type="range" min="0" max="1" step="0.005"
              class="mixer-fader"
              :title="dbLabel(master.volume) + ' dB'"
              @input="setMasterVolume(Number(($event.target as HTMLInputElement).value))"
            />
            <div class="mixer-meter relative h-28 w-2.5 overflow-hidden">
              <div
                class="absolute bottom-0 w-full transition-[height] duration-75"
                :class="masterLevel.clipping ? 'bg-status-failed' : 'bg-gradient-to-t from-accent1 via-accent1 to-accent2'"
                :style="{ height: `${meterHeight(masterLevel.peak)}%` }"
              ></div>
            </div>
          </div>
          <span class="rounded bg-bg/70 px-1.5 py-0.5 text-[9px] font-medium tabular-nums text-text-dim">{{ dbLabel(master.volume) }} dB</span>
        </div>

        <!-- One per track -->
        <div
          v-for="(lane, index) in lanes"
          :key="lane.id"
          class="flex w-[68px] shrink-0 cursor-pointer flex-col items-center gap-1.5 px-1.5 py-2 transition-colors"
          :class="selected === index ? 'bg-panel-3' : 'bg-panel hover:bg-panel-2/70'"
          @click="emit('select', index)"
        >
          <div
            class="h-1 w-full rounded-full"
            :style="{ background: lane.color ?? 'var(--color-accent2)' }"
          ></div>
          <div class="flex w-full items-center gap-1 px-0.5">
            <span class="shrink-0 text-[9px] font-semibold tabular-nums text-text-faint">{{ String(index + 1).padStart(2, '0') }}</span>
            <span class="min-w-0 flex-1 truncate text-[10px] font-medium text-text" :title="lane.name">
              {{ lane.name }}
            </span>
          </div>

          <!-- Pan trim -->
          <input
            :value="lane.settings.pan"
            type="range" min="-1" max="1" step="0.02"
            class="mixer-pan"
            :title="`${t('dawMixer.pan')} ${lane.settings.pan.toFixed(2)}`"
            @click.stop
            @input="setLanePan(index, Number(($event.target as HTMLInputElement).value))"
          />

          <div class="flex flex-1 items-end gap-1.5">
            <input
              :value="gainToFader(lane.settings.volume)"
              type="range" min="0" max="1" step="0.005"
              class="mixer-fader"
              :title="dbLabel(lane.settings.volume) + ' dB'"
              @click.stop
              @input="setLaneVolume(index, Number(($event.target as HTMLInputElement).value))"
            />
            <div class="mixer-meter relative h-28 w-2.5 overflow-hidden">
              <div
                class="absolute bottom-0 w-full transition-[height] duration-75"
                :class="laneLevels[index]?.clipping ? 'bg-status-failed' : 'bg-gradient-to-t from-accent1 via-accent1 to-accent2'"
                :style="{ height: `${meterHeight(laneLevels[index]?.peak ?? 0)}%` }"
              ></div>
            </div>
          </div>

          <div class="flex gap-1">
            <DawButton
              size="xs"
              class="w-5 px-0 font-semibold"
              :active="lane.settings.muted"
              accent="var(--color-status-failed)"
              @click.stop="toggle(index, 'muted')"
            >M</DawButton>
            <DawButton
              size="xs"
              class="w-5 px-0 font-semibold"
              accent="var(--color-status-queued)"
              :active="lane.settings.solo"
              @click.stop="toggle(index, 'solo')"
            >S</DawButton>
          </div>
          <span class="rounded bg-bg/70 px-1.5 py-0.5 text-[9px] tabular-nums text-text-faint">{{ dbLabel(lane.settings.volume) }}</span>
        </div>
      </div>

      <!-- Insert rack for the selected strip -->
      <div class="w-64 shrink-0 border-l border-border bg-panel-2/50 p-2.5">
        <p class="mb-1.5 text-[10px] font-semibold uppercase tracking-wider text-text-faint">
          {{ t('dawMixer.inserts') }}
        </p>
        <p v-if="selected == null" class="text-[10px] leading-snug text-text-faint">
          {{ t('dawMixer.masterNoInserts') }}
        </p>

        <ul v-else class="space-y-1">
          <li v-for="(slot, index) in slots" :key="index">
            <DawButton
              size="xs"
              class="w-full justify-start gap-1.5"
              :class="slot ? '' : 'border-dashed border-border text-text-faint'"
              :active="Boolean(slot)"
              @click="emit('openPlugins', { laneIndex: selected!, pluginPath: slot?.path })"
            >
              <span class="w-3.5 shrink-0 text-[9px] tabular-nums opacity-50">{{ String(index + 1).padStart(2, '0') }}</span>
              <span class="truncate">{{ slot ? slot.name : t('dawMixer.emptySlot') }}</span>
            </DawButton>
          </li>
        </ul>

        <p v-if="selected != null" class="mt-2 text-[9px] leading-snug text-text-faint">
          {{ t('dawMixer.printedNote') }}
        </p>

        <!-- Live inserts: Web Audio effects that run while you listen. -->
        <div v-if="selected != null" class="mt-3 border-t border-border pt-2">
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
      #1a202c 9px 10px,
      #090b0f 10px 14px,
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
  border: 1px solid #424f68;
  background: linear-gradient(180deg,
    #354156 0%, #242c3c 42%,
    #24e1c0 44%, #24e1c0 56%,
    #1c2330 58%, #141923 100%);
  box-shadow: 0 2px 5px rgba(0, 0, 0, 0.65);
}

.mixer-meter {
  background: #090b0f;
  border: 1px solid #222938;
  border-radius: 2px;
}

.mixer-meter::after {
  content: '';
  position: absolute;
  inset: 0;
  pointer-events: none;
  background: repeating-linear-gradient(0deg, transparent 0 3px, rgba(9, 11, 15, 0.85) 3px 4px);
}

.mixer-pan {
  width: 52px;
  height: 4px;
}

.mixer-pan::-webkit-slider-thumb {
  width: 8px;
  height: 12px;
}
</style>
