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
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import * as engineInput from '../../api/engineInput'
import type { InputDevice, SavedTake } from '../../api/engineInput'
import DawButton from '../shared/daw/DawButton.vue'
import DawSelect from '../shared/daw/DawSelect.vue'
import DawToggle from '../shared/daw/DawToggle.vue'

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

async function toggleMonitor(value?: boolean): Promise<void> {
  if (!open.value) return
  monitor.value = value ?? !monitor.value
  await engineInput.inputMonitor(monitor.value).catch((e) => {
    monitor.value = !monitor.value
    error.value = e instanceof Error ? e.message : String(e)
  })
}

const deviceOptions = computed(() =>
  devices.value.map((device) => ({ value: device.id, label: device.name })),
)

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
      <DawSelect
        class="min-w-0 flex-1"
        :model-value="selected"
        :options="deviceOptions"
        @update:model-value="selected = $event"
      />
      <DawButton :title="t('input.open')" @click="toggleOpen">
        {{ open ? '⏹' : '⏻' }}
      </DawButton>
    </div>

    <p v-if="deviceName" class="truncate text-[9px] text-text-faint">{{ deviceName }}</p>

    <div class="flex items-center gap-1">
      <DawToggle
        class="flex-1"
        :model-value="monitor"
        label="MON"
        :disabled="!open"
        @update:model-value="toggleMonitor"
      />
      <DawButton
        class="flex-1"
        :active="armed"
        accent="var(--color-status-queued)"
        @click="armed = !armed"
      >ARM</DawButton>
      <DawButton
        class="flex-1"
        :active="recording"
        accent="var(--color-status-failed)"
        :disabled="busy || (!armed && !recording)"
        @click="toggleRecord"
      >{{ recording ? t('input.stop') : t('input.record') }}</DawButton>
    </div>

    <p v-if="recording" class="flex items-center gap-1 text-[10px] text-status-failed">
      <span class="h-1.5 w-1.5 animate-pulse rounded-full bg-status-failed"></span>
      {{ t('input.recording') }}
    </p>
    <p v-if="error" class="text-[10px] leading-snug text-status-failed">{{ error }}</p>
  </section>
</template>
