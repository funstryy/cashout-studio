/**
 * Live VST3 inserts in the native engine, and their state.
 *
 * The engine owns the plugin instance; these calls only drive it. State is
 * what makes a live insert survive save and reopen: the project stores the
 * blob, and reopening hands it back.
 */
import { apiJson } from './http'

export interface VstInsertLoaded {
  ok: boolean
  name?: string
  parameters?: number
}

export function insertVst(track: number, slot: number, path: string): Promise<VstInsertLoaded> {
  return apiJson<VstInsertLoaded>('/api/engine/insert', { track, slot, path })
}

export function readVstState(track: number, slot: number): Promise<{ ok: boolean; state: string }> {
  return apiJson<{ ok: boolean; state: string }>('/api/engine/insert/state', { track, slot })
}

export function writeVstState(track: number, slot: number, state: string): Promise<unknown> {
  return apiJson('/api/engine/insert/set-state', { track, slot, state })
}
