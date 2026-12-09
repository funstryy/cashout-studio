import { describe, expect, it } from 'vitest'
import { clearAutosave, isRecoverable, readAutosave, writeAutosave } from '../projectAutosave'
import type { TimelineProject } from '../timelineTypes'

/** A Map-backed Storage, since node has none. */
function fakeStorage(): Storage {
  const map = new Map<string, string>()
  return {
    get length() { return map.size },
    clear: () => map.clear(),
    getItem: (key: string) => map.get(key) ?? null,
    key: (index: number) => [...map.keys()][index] ?? null,
    removeItem: (key: string) => { map.delete(key) },
    setItem: (key: string, value: string) => { map.set(key, value) },
  }
}

const project = { version: 2, lanes: [], master: {}, pxPerSecond: 40 } as unknown as TimelineProject

describe('projectAutosave', () => {
  it('round-trips an entry per project', () => {
    const storage = fakeStorage()
    writeAutosave({ projectId: 7, projectName: 'Song', savedAt: 1000, project }, storage)
    const entry = readAutosave(7, storage)
    expect(entry?.projectName).toBe('Song')
    expect(entry?.savedAt).toBe(1000)
    expect(readAutosave(8, storage)).toBeNull()
  })

  it('separates an unsaved project from saved ones', () => {
    const storage = fakeStorage()
    writeAutosave({ projectId: null, projectName: 'New', savedAt: 1, project }, storage)
    expect(readAutosave(null, storage)?.projectName).toBe('New')
    expect(readAutosave(1, storage)).toBeNull()
  })

  it('clears only the requested project', () => {
    const storage = fakeStorage()
    writeAutosave({ projectId: 1, projectName: 'A', savedAt: 1, project }, storage)
    writeAutosave({ projectId: 2, projectName: 'B', savedAt: 1, project }, storage)
    clearAutosave(1, storage)
    expect(readAutosave(1, storage)).toBeNull()
    expect(readAutosave(2, storage)?.projectName).toBe('B')
  })

  it('survives corrupt data and missing storage', () => {
    const storage = fakeStorage()
    storage.setItem('cashout_autosave_v2_3', '{not json')
    expect(readAutosave(3, storage)).toBeNull()
    expect(readAutosave(3, undefined)).toBeNull()
  })

  it('offers only recent, different snapshots', () => {
    const entry = { projectId: 1, projectName: 'A', savedAt: 10_000, project }
    expect(isRecoverable(entry, project, 20_000)).toBe(false) // identical
    expect(isRecoverable(null, project, 20_000)).toBe(false)
    expect(isRecoverable(entry, { ...project, bpm: 90 } as TimelineProject, 20_000)).toBe(true)
    expect(isRecoverable(entry, { ...project, bpm: 90 } as TimelineProject, 10_000 + 8 * 24 * 3600 * 1000)).toBe(false)
  })
})
