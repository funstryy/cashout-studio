<script setup lang="ts">
/**
 * Input: pick a capture device, monitor it, arm, and record a take.
 *
 * The device is opened by the native engine (WASAPI), not the browser. A
 * finished take is saved into the library by the backend and handed to the
 * workspace, which drops it on the Playlist - this panel never touches the
 * timeline itself.
 *
 * Leaving the panel closes the device and stops monitoring, so a forgotten
 * open microphone does not outlive the screen it was opened from.
 */
import { onBeforeUnmount, onMounted, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import * as engineInput from '../../api/engineInput'
import type { InputDevice, SavedTake } from '../../api/engineInput'

const emit = defineEmits<{ saved: [take: SavedTake] }>()
const { t } = useI18n()

const devices = ref<InputDevice[]>([])
const selected = ref('')
const open = ref(false)
const deviceName = ref('')
const monitor = ref(false)
const armed = ref(false)
const recording = ref(false)
const busy = ref(false)
const error = ref('')

async function refresh(): Promise<void> {
  try {
    devices.value = await engineInput.inputDevices()
    if (!devices.value.some((d) => d.id === selected.value)) selected.value = devices.value[0]?.id ?? ''
    const status = await engineInput.inputStatus()
    open.value = status.open
    deviceName.value = status.name
  } catch (e) {
    error.value = e instanceof Error ? e.message : String(e)
  }
}

async function toggleOpen(): Promise<void> {
  error.value = ''
  try {
    if (open.value) {
      await engineInput.inputMonitor(false)
      monitor.value = false
      await engineInput.inputClose()
      open.value = false
      deviceName.value = ''
    } else {
      await engineInput.inputOpen(selected.value)
      open.value = true
      const status = await engineInput.inputStatus()
      deviceName.value = status.name
    }
  } catch (e) {
    error.value = e instanceof Error ? e.message : String(e)
  }
}

async function toggleMonitor(): Promise<void> {
  if (!open.value) return
  monitor.value = !monitor.value
  await engineInput.inputMonitor(monitor.value).catch((e) => {
    monitor.value = !monitor.value
    error.value = e instanceof Error ? e.message : String(e)
  })
}

async function toggleRecord(): Promise<void> {
  if (busy.value) return
  busy.value = true
  error.value = ''
  try {
    if (!recording.value) {
      if (!open.value) await toggleOpen()
      if (!open.value) return
      await engineInput.inputRecord(true)
      recording.value = true
    } else {
      await engineInput.inputRecord(false)
      recording.value = false
      const take = await engineInput.inputSave(`Take ${new Date().toLocaleTimeString()}`)
      emit('saved', take)
    }
  } catch (e) {
    error.value = e instanceof Error ? e.message : String(e)
    recording.value = false
  } finally {
    busy.value = false
  }
}

onMounted(refresh)
onBeforeUnmount(() => {
  if (recording.value) void engineInput.inputRecord(false)
  if (monitor.value) void engineInput.inputMonitor(false)
  if (open.value) void engineInput.inputClose()
})
</script>

<template>
  <section class="space-y-1.5">
    <div class="flex items-center gap-1 text-[10px] text-text-dim">
      <span
        class="led h-[5px] w-[5px] shrink-0"
        :class="open ? 'bg-status-done text-status-done' : 'bg-panel-3 text-transparent'"
      ></span>
      <select v-model="selected" class="min-w-0 flex-1 rounded border border-border bg-panel-2 px-1 py-0.5 text-[10px] text-text">
        <option v-for="device in devices" :key="device.id" :value="device.id">{{ device.name }}</option>
      </select>
      <button type="button" class="key h-5 px-1 text-[10px]" :title="t('input.open')" @click="toggleOpen">
        {{ open ? '⏹' : '⏻' }}
      </button>
    </div>

    <p v-if="deviceName" class="truncate text-[9px] text-text-faint">{{ deviceName }}</p>

    <div class="flex items-center gap-1">
      <button
        type="button"
        class="key h-5 flex-1 text-[10px]"
        :class="monitor ? 'key-on' : ''"
        :disabled="!open"
        @click="toggleMonitor"
      >MON</button>
      <button
        type="button"
        class="key h-5 flex-1 text-[10px]"
        :class="armed ? 'key-on' : ''"
        style="--key-accent: var(--color-status-queued)"
        @click="armed = !armed"
      >ARM</button>
      <button
        type="button"
        class="key h-5 flex-1 text-[10px]"
        :class="recording ? 'key-on' : ''"
        style="--key-accent: var(--color-status-failed)"
        :disabled="busy || (!armed && !recording)"
        @click="toggleRecord"
      >{{ recording ? t('input.stop') : t('input.record') }}</button>
    </div>

    <p v-if="recording" class="flex items-center gap-1 text-[10px] text-status-failed">
      <span class="h-1.5 w-1.5 animate-pulse rounded-full bg-status-failed"></span>
      {{ t('input.recording') }}
    </p>
    <p v-if="error" class="text-[10px] leading-snug text-status-failed">{{ error }}</p>
  </section>
</template>
