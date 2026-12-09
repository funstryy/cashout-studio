import { apiFetch, apiJson } from './http'

export interface InputDevice {
  id: string
  name: string
  mixRate: number
  channels: number
}

export interface InputStatus {
  open: boolean
  name: string
}

export interface SavedTake {
  id: number
  title: string
  audio_url: string
  seconds: number
}

export function inputDevices(): Promise<InputDevice[]> {
  return apiFetch<{ devices: InputDevice[] }>('/api/engine/input/devices').then((r) => r.devices)
}

export function inputStatus(): Promise<InputStatus> {
  return apiFetch<InputStatus>('/api/engine/input/status')
}

export function inputOpen(device: string): Promise<unknown> {
  return apiJson('/api/engine/input/open', { device })
}

export function inputClose(): Promise<unknown> {
  return apiJson('/api/engine/input/close', {})
}

export function inputMonitor(enabled: boolean, gain = 1): Promise<unknown> {
  return apiJson('/api/engine/input/monitor', { enabled, gain })
}

export function inputRecord(start: boolean): Promise<unknown> {
  return apiJson('/api/engine/input/record', { start })
}

/** Drains the recorded take into the library and returns the new track. */
export function inputSave(title: string): Promise<SavedTake> {
  return apiJson<SavedTake>('/api/engine/input/save', { title })
}
