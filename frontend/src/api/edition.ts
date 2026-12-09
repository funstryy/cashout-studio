import { apiFetch } from './http'

export type EditionId = 'core' | 'producer' | 'complete'

export interface EditionEntry {
  edition: EditionId
  label: string
  description: string
  features: string[]
}

export interface EditionInfo extends EditionEntry {
  all_editions: EditionEntry[]
}

/** What this installation was packaged with. Read-only, no AI involved. */
export function getEdition(): Promise<EditionInfo> {
  return apiFetch<EditionInfo>('/api/edition')
}
