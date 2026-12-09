import { apiFetch, apiJson } from './http'

export interface NativeMidiDevice {
  index: number
  name: string
}

export interface NativeMidiStatus {
  open: boolean
  device: number
  name: string
  channel: number
  monitor: boolean
  record: boolean
  dropped: number
}

/** A note as the engine recorded it: times in seconds on the project clock. */
export interface RecordedNote {
  key: number
  start: number
  length: number
  velocity: number
}

export async function midiDevices(): Promise<NativeMidiDevice[]> {
  return (await apiFetch<{ devices: NativeMidiDevice[] }>('/api/engine/midi/devices')).devices
}

export function midiOpen(device: number): Promise<unknown> {
  return apiJson('/api/engine/midi/open', { device })
}

export function midiClose(): Promise<unknown> {
  return apiJson('/api/engine/midi/close', {})
}

export function midiRoute(channel: number, monitor: boolean): Promise<unknown> {
  return apiJson('/api/engine/midi/route', { channel, monitor })
}

export function midiRecord(record: boolean): Promise<unknown> {
  return apiJson('/api/engine/midi/record', { record })
}

export async function midiTake(): Promise<RecordedNote[]> {
  return (await apiFetch<{ notes: RecordedNote[] }>('/api/engine/midi/take')).notes
}

export function midiPanic(): Promise<unknown> {
  return apiJson('/api/engine/midi/panic', {})
}

export function midiStatus(): Promise<NativeMidiStatus> {
  return apiFetch<NativeMidiStatus>('/api/engine/midi/status')
}
