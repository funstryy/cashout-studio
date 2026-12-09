import { apiFetch, apiJson } from './http'

export interface Preset {
  id: string
  name: string
  kind: 'instrument' | 'effect'
  state: unknown
  createdAt?: string
}

export function listPresets(kind?: 'instrument' | 'effect'): Promise<Preset[]> {
  return apiFetch<Preset[]>(`/api/presets${kind ? `?kind=${kind}` : ''}`)
}

export function savePreset(name: string, kind: 'instrument' | 'effect', state: unknown): Promise<Preset> {
  return apiJson<Preset>('/api/presets', { name, kind, state })
}

export function renamePreset(id: string, name: string): Promise<Preset> {
  return apiJson<Preset>(`/api/presets/${id}`, { name }, 'PATCH')
}

export function deletePreset(id: string): Promise<void> {
  return apiFetch<void>(`/api/presets/${id}`, { method: 'DELETE' })
}
