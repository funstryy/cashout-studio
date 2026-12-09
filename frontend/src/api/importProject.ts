import { apiFetch } from './http'

export interface FlpImportReport {
  format: string
  sourceVersion: string
  tempo: number
  channelsImported: number
  channelsSkipped: { name: string; reason: string }[]
  patternsImported: number
  notesImported: number
  audioClipsImported: number
  patternClipsNotImported: number
  missingSamples: string[]
  failedSamples: string[]
  approximated: string[]
  warnings: string[]
}

export interface FlpImportResult {
  id: number
  name: string
  report: FlpImportReport
}

export interface FlpImportStatus {
  available: boolean
  engine: string | null
}

/** Whether the native engine that reads FL projects is installed. */
export function flpStatus(): Promise<FlpImportStatus> {
  return apiFetch<FlpImportStatus>('/api/import/flp/status')
}

/** Reads an FL Studio project and creates a Cashout project from it. */
export function importFlp(file: File): Promise<FlpImportResult> {
  const form = new FormData()
  form.append('project', file)
  return apiFetch<FlpImportResult>('/api/import/flp', { method: 'POST', body: form })
}
