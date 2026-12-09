import { describe, expect, it } from 'vitest'
import { DEFAULT_PREFERENCES, INTRO_KEY, LOCALE_KEY, readPreferences, writePreferences } from '../preferences'

function fakeStorage(initial: Record<string, string> = {}): Storage {
  const map = new Map(Object.entries(initial))
  return {
    get length() { return map.size },
    clear: () => map.clear(),
    getItem: (key: string) => map.get(key) ?? null,
    key: (index: number) => [...map.keys()][index] ?? null,
    removeItem: (key: string) => { map.delete(key) },
    setItem: (key: string, value: string) => { map.set(key, value) },
  }
}

describe('preferences', () => {
  it('defaults when nothing is stored', () => {
    expect(readPreferences(fakeStorage())).toEqual(DEFAULT_PREFERENCES)
  })

  it('reads the keys the components already use', () => {
    const storage = fakeStorage({ [LOCALE_KEY]: 'ru', [INTRO_KEY]: '1' })
    expect(readPreferences(storage)).toEqual({ locale: 'ru', introDisabled: true })
  })

  it('ignores a malformed locale', () => {
    expect(readPreferences(fakeStorage({ [LOCALE_KEY]: 'klingon' })).locale).toBe('en')
  })

  it('writes a patch and returns the merged result', () => {
    const storage = fakeStorage({ [LOCALE_KEY]: 'ru' })
    const result = writePreferences({ introDisabled: true }, storage)
    expect(result).toEqual({ locale: 'ru', introDisabled: true })
    expect(storage.getItem(INTRO_KEY)).toBe('1')
    expect(storage.getItem(LOCALE_KEY)).toBe('ru')
  })

  it('survives missing storage', () => {
    expect(readPreferences(undefined as unknown as Storage)).toBeTruthy()
  })
})
