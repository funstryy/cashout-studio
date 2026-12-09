/**
 * Native MIDI input, through the backend to Cashout's audio engine.
 *
 * The browser's Web MIDI is deliberately not used: the device is opened by the
 * native engine (WinMM), and this composable only talks to Cashout's own
 * backend. It owns the UI-side lifecycle - enumerate, open, route, record,
 * panic - and a slow status poll while a device is open.
 */
import { onBeforeUnmount, ref } from 'vue'
import * as midi from '../api/nativeMidi'

export function useNativeMidi() {
  const devices = ref<midi.NativeMidiDevice[]>([])
  const selected = ref(-1)
  const status = ref<midi.NativeMidiStatus | null>(null)
  const recording = ref(false)
  const monitor = ref(true)
  const error = ref('')
  let poll: number | undefined

  function reason(e: unknown): string {
    return e instanceof Error ? e.message : String(e)
  }

  async function refreshDevices(): Promise<void> {
    try {
      devices.value = await midi.midiDevices()
      if (selected.value < 0 || !devices.value.some((device) => device.index === selected.value)) {
        selected.value = devices.value[0]?.index ?? -1
      }
    } catch (e) {
      error.value = reason(e)
    }
  }

  async function openDevice(): Promise<void> {
    if (!devices.value.length) await refreshDevices()
    if (selected.value < 0) return
    try {
      await midi.midiOpen(selected.value)
      status.value = await midi.midiStatus()
      startPolling()
    } catch (e) {
      error.value = reason(e)
    }
  }

  async function closeDevice(): Promise<void> {
    try {
      await midi.midiClose()
    } catch (e) {
      error.value = reason(e)
    } finally {
      status.value = null
      stopPolling()
    }
  }

  async function route(channel: number): Promise<void> {
    try {
      await midi.midiRoute(channel, monitor.value)
    } catch (e) {
      error.value = reason(e)
    }
  }

  async function setMonitor(on: boolean): Promise<void> {
    monitor.value = on
    if (status.value?.open) await midi.midiRoute(status.value.channel, on)
  }

  async function startRecording(): Promise<void> {
    await midi.midiRecord(true)
    recording.value = true
  }

  async function stopRecording(): Promise<midi.RecordedNote[]> {
    recording.value = false
    await midi.midiRecord(false)
    return midi.midiTake()
  }

  async function panic(): Promise<void> {
    recording.value = false
    try {
      await midi.midiPanic()
    } catch {
      // The engine may already be gone; nothing left to panic.
    }
  }

  function startPolling(): void {
    if (poll !== undefined) return
    poll = window.setInterval(async () => {
      try {
        status.value = await midi.midiStatus()
      } catch {
        // Keep the last known status; the next poll can recover.
      }
    }, 1000)
  }

  function stopPolling(): void {
    if (poll !== undefined) window.clearInterval(poll)
    poll = undefined
  }

  onBeforeUnmount(() => {
    void panic()
    stopPolling()
  })

  return {
    devices,
    selected,
    status,
    recording,
    monitor,
    error,
    refreshDevices,
    openDevice,
    closeDevice,
    route,
    setMonitor,
    startRecording,
    stopRecording,
    panic,
  }
}
