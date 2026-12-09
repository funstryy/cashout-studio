/**
 * Autosave and recovery.
 *
 * The project lives in SQLite through the backend, but an unsaved edit is
 * lost if the window closes, the backend dies or the machine does. A small
 * local snapshot, written while the project is dirty, is enough to offer it
 * back on the next open - and it is kept out of the library so a recovery
 * copy never masquerades as a real project.
 *
 * One key per project ("new" for an unsaved one), so opening project A never
 * offers B's unsaved work.
 */
import type { TimelineProject } from './timelineTypes'

const PREFIX = 'cashout_autosave_v2_'

export interface AutosaveEntry {
  projectId: number | null
  projectName: string
  /** Milliseconds since the epoch. */
  savedAt: number
  project: TimelineProject
}

function keyFor(projectId: number | null): string {
  return `${PREFIX}${projectId ?? 'new'}`
}

function storageOrNull(storage?: Storage): Storage | null {
  if (storage) return storage
  try {
    return typeof localStorage !== 'undefined' ? localStorage : null
  } catch {
    return null // private mode, or a non-browser test environment
  }
}

export function writeAutosave(entry: AutosaveEntry, storage?: Storage): boolean {
  const target = storageOrNull(storage)
  if (!target) return false
  try {
    target.setItem(keyFor(entry.projectId), JSON.stringify(entry))
    return true
  } catch {
    // Quota or private mode. Autosave is best effort and must never break an edit.
    return false
  }
}

export function readAutosave(projectId: number | null, storage?: Storage): AutosaveEntry | null {
  const target = storageOrNull(storage)
  if (!target) return null
  try {
    const raw = target.getItem(keyFor(projectId))
    if (!raw) return null
    const parsed = JSON.parse(raw) as AutosaveEntry
    if (!parsed || typeof parsed.savedAt !== 'number' || !parsed.project) return null
    return parsed
  } catch {
    return null
  }
}

export function clearAutosave(projectId: number | null, storage?: Storage): void {
  const target = storageOrNull(storage)
  try {
    target?.removeItem(keyFor(projectId))
  } catch {
    // Nothing to clear in a storage that cannot be written.
  }
}

/**
 * Whether an autosave is worth offering: recent enough to be a crash
 * recovery rather than archaeology, and different from what just loaded.
 */
export function isRecoverable(entry: AutosaveEntry | null, current: TimelineProject, now = Date.now()): boolean {
  if (!entry) return false
  const age = now - entry.savedAt
  if (age < 0 || age > 7 * 24 * 60 * 60 * 1000) return false
  return JSON.stringify(entry.project) !== JSON.stringify(current)
}
