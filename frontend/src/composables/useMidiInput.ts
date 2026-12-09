/**
 * MIDI input devices (Web MIDI, supported by the WebView2/Chromium shell).
 *
 * Device lifecycle lives here: enumeration, selection, removal and
 * reconnection. Parsing and recording are in audio/midiInput.ts, and the
 * channel rack decides what an event does.
 *
 * No dependency is added: Web MIDI is part of the browser the studio already
 * runs in. The device types are declared locally so a change in the DOM
 * typings cannot break the build.
 */
import { onBeforeUnmount, ref } from 'vue'
import { parseMidiMessage } from '../audio/midiInput'
import type { MidiEvent } from '../audio/midiInput'

interface MidiPortLike {
  id: string
  name: string | null
  state: string
  onmidimessage: ((message: { data: Uint8Array }) => void) | null
}

interface MidiAccessLike {
  inputs: Map<string, MidiPortLike>
  onstatechange: (() => void) | null
}

type MidiNavigator = {
  requestMIDIAccess?: (options?: { sysex?: boolean }) => Promise<MidiAccessLike>
}

const SELECTED_KEY = 'cashout_midi_input'

export type MidiStatus = 'unsupported' | 'idle' | 'requesting' | 'connected' | 'error'

export function useMidiInput(onEvent: (event: MidiEvent) => void, onPanic: () => void) {
  const supported =
    typeof navigator !== 'undefined' &&
    typeof (navigator as unknown as MidiNavigator).requestMIDIAccess === 'function'

  const inputs = ref<{ id: string; name: string }[]>([])
  const selected = ref(readSelected())
  const status = ref<MidiStatus>(supported ? 'idle' : 'unsupported')
  const error = ref('')

  let access: MidiAccessLike | null = null

  function readSelected(): string {
    try {
      return localStorage.getItem(SELECTED_KEY) ?? ''
    } catch {
      return ''
    }
  }

  function remember(id: string): void {
    try {
      localStorage.setItem(SELECTED_KEY, id)
    } catch {
      // Private mode: the choice simply is not remembered.
    }
  }

  function onMessage(portId: string, data: Uint8Array): void {
    if (portId !== selected.value) return
    const event = parseMidiMessage(data)
    if (event) onEvent(event)
  }

  function attach(): void {
    if (!access) return
    for (const port of access.inputs.values()) {
      port.onmidimessage = (message) => onMessage(port.id, message.data)
    }
  }

  /** After a device appears or disappears. A vanished selection falls back to
   *  the first remaining device, and every held note is released first. */
  function refresh(): void {
    if (!access) return
    const previous = selected.value
    inputs.value = [...access.inputs.values()]
      .filter((port) => port.state !== 'disconnected')
      .map((port) => ({ id: port.id, name: port.name ?? port.id }))
    if (!inputs.value.some((port) => port.id === selected.value)) {
      selected.value = inputs.value[0]?.id ?? ''
    }
    if (previous !== selected.value) onPanic()
    attach()
    status.value = selected.value && access ? 'connected' : 'idle'
  }

  async function start(): Promise<void> {
    if (!supported || access) return
    status.value = 'requesting'
    error.value = ''
    try {
      const midi = navigator as unknown as MidiNavigator
      access = await midi.requestMIDIAccess!({ sysex: false })
      access.onstatechange = () => refresh()
      refresh()
    } catch (e) {
      status.value = 'error'
      error.value = e instanceof Error ? e.message : String(e)
    }
  }

  function select(id: string): void {
    onPanic()
    selected.value = id
    remember(id)
    status.value = id ? 'connected' : 'idle'
  }

  function stop(): void {
    onPanic()
    if (access) {
      for (const port of access.inputs.values()) port.onmidimessage = null
    }
    access = null
    inputs.value = []
    status.value = supported ? 'idle' : 'unsupported'
  }

  onBeforeUnmount(() => {
    onPanic()
    if (access) {
      for (const port of access.inputs.values()) port.onmidimessage = null
    }
  })

  return { supported, inputs, selected, status, error, start, stop, select }
}
