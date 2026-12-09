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

</script>

<template>
  <section class="overflow-hidden">
    <div class="flex">
      <!-- Strips -->
      <div class="flex min-w-0 flex-1 gap-px overflow-x-auto bg-border/40 p-px">
        <!-- Master, pinned first the way FL pins it -->
        <div
          class="flex w-[58px] shrink-0 flex-col items-center gap-1 px-1 py-2 transition-colors"
          :class="selected == null ? 'bg-panel-3' : 'bg-panel hover:bg-panel-2'"
          @click="emit('select', null)"
        >
          <span class="text-[10px] font-semibold text-accent1">{{ t('dawMixer.master') }}</span>
          <div class="flex flex-1 items-end gap-1">
            <input
              :value="gainToFader(master.volume)"
              type="range" min="0" max="1" step="0.005"
              class="mixer-fader"
              :title="dbLabel(master.volume) + ' dB'"
              @input="setMasterVolume(Number(($event.target as HTMLInputElement).value))"
            />
            <div class="relative h-24 w-2 overflow-hidden rounded-sm bg-panel-2">
              <div
                class="absolute bottom-0 w-full transition-[height] duration-75"
                :class="masterLevel.clipping ? 'bg-status-failed' : 'bg-gradient-to-t from-accent1 to-accent2'"
                :style="{ height: `${meterHeight(masterLevel.peak)}%` }"
              ></div>
            </div>
          </div>
          <span class="text-[9px] tabular-nums text-text-faint">{{ dbLabel(master.volume) }}</span>
        </div>

        <!-- One per track -->
        <div
          v-for="(lane, index) in lanes"
          :key="lane.id"
          class="flex w-[58px] shrink-0 cursor-pointer flex-col items-center gap-1 px-1 py-2 transition-colors"
          :class="selected === index ? 'bg-panel-3' : 'bg-panel hover:bg-panel-2'"
          @click="emit('select', index)"
        >
          <span class="w-full truncate text-center text-[9px] text-text-dim" :title="lane.name">
            {{ lane.name }}
          </span>

          <!-- Pan: a slim horizontal strip rather than a knob. A knob drawn
               at this size is a dot you cannot aim at. -->
          <input
            :value="lane.settings.pan"
            type="range" min="-1" max="1" step="0.02"
            class="mixer-pan"
            :title="`${t('dawMixer.pan')} ${lane.settings.pan.toFixed(2)}`"
            @click.stop
            @input="setLanePan(index, Number(($event.target as HTMLInputElement).value))"
          />

          <div class="flex flex-1 items-end gap-1">
            <input
              :value="gainToFader(lane.settings.volume)"
              type="range" min="0" max="1" step="0.005"
              class="mixer-fader"
              :title="dbLabel(lane.settings.volume) + ' dB'"
              @click.stop
              @input="setLaneVolume(index, Number(($event.target as HTMLInputElement).value))"
            />
            <div class="relative h-24 w-2 overflow-hidden rounded-sm bg-panel-2">
              <div
                class="absolute bottom-0 w-full transition-[height] duration-75"
                :class="laneLevels[index]?.clipping ? 'bg-status-failed' : 'bg-gradient-to-t from-accent1 to-accent2'"
                :style="{ height: `${meterHeight(laneLevels[index]?.peak ?? 0)}%` }"
              ></div>
            </div>
          </div>

          <div class="flex gap-0.5">
            <button
              type="button"
              class="rounded px-1 text-[9px] font-semibold transition-colors"
              :class="lane.settings.muted ? 'bg-status-failed/30 text-status-failed' : 'text-text-faint hover:text-text'"
              @click.stop="toggle(index, 'muted')"
            >M</button>
            <button
              type="button"
              class="rounded px-1 text-[9px] font-semibold transition-colors"
              :class="lane.settings.solo ? 'bg-accent1/30 text-accent1' : 'text-text-faint hover:text-text'"
              @click.stop="toggle(index, 'solo')"
            >S</button>
          </div>
          <span class="text-[9px] tabular-nums text-text-faint">{{ dbLabel(lane.settings.volume) }}</span>
        </div>
      </div>

      <!-- Insert rack for the selected strip -->
      <div class="w-56 shrink-0 border-l border-border bg-panel-2/40 p-2">
        <p class="mb-1.5 text-[10px] font-semibold uppercase tracking-wider text-text-faint">
          {{ t('dawMixer.inserts') }}
        </p>
        <p v-if="selected == null" class="text-[10px] leading-snug text-text-faint">
          {{ t('dawMixer.masterNoInserts') }}
        </p>

        <ul v-else class="space-y-0.5">
          <li v-for="(slot, index) in slots" :key="index">
            <button
              type="button"
              class="flex w-full items-center gap-1.5 rounded border px-1.5 py-1 text-left text-[10px] transition-colors"
              :class="slot
                ? 'border-accent1/30 bg-accent1/10 text-text hover:border-accent1/60'
                : 'border-dashed border-border text-text-faint hover:border-accent1/40 hover:text-text-dim'"
              @click="emit('openPlugins', { laneIndex: selected!, pluginPath: slot?.path })"
            >
              <span class="w-3 shrink-0 tabular-nums opacity-50">{{ index + 1 }}</span>
              <span class="truncate">{{ slot ? slot.name : t('dawMixer.emptySlot') }}</span>
            </button>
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
            <select
              class="min-w-0 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text"
              :title="t('dawMixer.addLive')"
              @change="addInsert(($event.target as HTMLSelectElement).value); ($event.target as HTMLSelectElement).value = ''"
            >
              <option value="">+</option>
              <option v-for="kind in EFFECT_ORDER" :key="kind" :value="kind">{{ EFFECTS[kind].label }}</option>
            </select>
          </div>

          <p v-if="!liveInserts.length" class="text-[9px] leading-snug text-text-faint">
            {{ t('dawMixer.liveEmpty') }}
          </p>

          <ul class="space-y-0.5">
            <li v-for="(effect, index) in liveInserts" :key="effect.id" class="flex items-center gap-0.5">
              <button
                type="button"
                class="w-3 shrink-0 text-[8px]"
                :class="effect.bypassed ? 'text-text-faint' : 'text-status-done'"
                :title="t('dawMixer.bypass')"
                @click="toggleBypass(effect.id)"
              >●</button>
              <button
                type="button"
                class="min-w-0 flex-1 truncate rounded border px-1 py-0.5 text-left text-[10px]"
                :class="editingInsert === effect.id
                  ? 'border-accent1/60 bg-accent1/10 text-text'
                  : 'border-border bg-panel text-text-dim hover:text-text'"
                @click="editingInsert = editingInsert === effect.id ? null : effect.id"
              >
                {{ index + 1 }}. {{ EFFECTS[effect.kind].label }}
              </button>
              <select
                class="w-11 shrink-0 rounded border border-border bg-panel px-0.5 text-[9px] text-text-dim"
                :value="selectedLane?.sidechains?.[String(index)] ?? -1"
                :title="t('dawMixer.sidechain')"
                @change="emit('sidechain', { slot: index, source: Number(($event.target as HTMLSelectElement).value) })"
              >
                <option :value="-1">SC</option>
                <option v-for="(other, otherIndex) in lanes.slice(0, selected ?? 0)" :key="other.id" :value="otherIndex">
                  {{ otherIndex + 1 }}
                </option>
              </select>
              <button type="button" class="px-0.5 text-[8px] text-text-faint hover:text-text" @click="moveInsert(effect.id, -1)">▲</button>
              <button type="button" class="px-0.5 text-[8px] text-text-faint hover:text-text" @click="moveInsert(effect.id, 1)">▼</button>
              <button type="button" class="px-0.5 text-[9px] text-status-failed/70 hover:text-status-failed" @click="removeInsert(effect.id)">✕</button>
            </li>
          </ul>

          <div v-if="editing" class="mt-1.5 space-y-1 rounded border border-border bg-panel p-1.5">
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
/*
 * Vertical faders. `writing-mode: vertical-lr` with direction reversed is
 * the one way to get a native range input to travel upwards and still be
 * draggable and keyboard-accessible - a rotated element keeps its original
 * hit box and ends up impossible to grab.
 */
.mixer-fader {
  writing-mode: vertical-lr;
  direction: rtl;
  width: 22px;
  height: 104px;
  padding: 0;
  /*
   * The throw is a slot cut down the middle of a wider landing, not a
   * coloured pill. Drawn with a gradient rather than a child element so the
   * input keeps its own hit box: the whole 22px is grabbable, which is what
   * makes a fader comfortable, while only the middle 6px looks cut.
   */
  background:
    linear-gradient(90deg,
      transparent 0 8px,
      #000 8px 9px,
      #03070c 9px 13px,
      rgba(255, 255, 255, 0.05) 13px 14px,
      transparent 14px 100%);
  border: 0;
  border-radius: 0;
  box-shadow: none;
}

/*
 * The cap has to turn with the fader. The thumb's width and height stay
 * physical under `writing-mode: vertical-lr`, so a cap authored for a
 * horizontal fader arrives on a vertical one standing on its end - which
 * is what it was doing: tall and narrow on a control that travels
 * vertically, when the whole point of the shape is that it is wide across
 * the throw and thin along it.
 */
.mixer-fader::-webkit-slider-thumb {
  width: 20px;
  height: 11px;
  background: linear-gradient(180deg,
    #46566b 0%, #2c3947 42%,
    #0b1117 43%, #0b1117 57%,
    #263140 58%, #131b25 100%);
}

.mixer-pan {
  width: 46px;
  height: 5px;
}

/* Pan is a trim, not a fader, so its cap is small and square-ish - the
   same distinction a desk makes between a throw you ride and a control you
   set once. */
.mixer-pan::-webkit-slider-thumb {
  width: 9px;
  height: 13px;
}
</style>
