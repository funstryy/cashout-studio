/**
 * Small, real application preferences.
 *
 * These already existed as loose localStorage keys read in different
 * components; this module is the one place that knows their names and
 * defaults, so a preferences screen and the components cannot disagree.
 * Only settings that actually take effect are listed - a switch that does
 * nothing would be worse than no switch.
 */
export interface Preferences {
  locale: 'en' | 'ru'
  /** Skips the intro on the next launch. The intro itself is never removed. */
  introDisabled: boolean
}

export const LOCALE_KEY = 'cashout_studio_locale'
export const INTRO_KEY = 'cashout_intro_disabled'

export const DEFAULT_PREFERENCES: Preferences = { locale: 'en', introDisabled: false }

function storageOrNull(storage?: Storage): Storage | null {
  if (storage) return storage
  try {
    return typeof localStorage !== 'undefined' ? localStorage : null
  } catch {
    return null
  }
}

export function readPreferences(storage?: Storage): Preferences {
  const target = storageOrNull(storage)
  if (!target) return { ...DEFAULT_PREFERENCES }
  let locale: Preferences['locale'] = DEFAULT_PREFERENCES.locale
  try {
    if (target.getItem(LOCALE_KEY) === 'ru') locale = 'ru'
    return { locale, introDisabled: target.getItem(INTRO_KEY) === '1' }
  } catch {
    return { ...DEFAULT_PREFERENCES }
  }
}

/** Writes a patch and returns the resulting preferences. */
export function writePreferences(patch: Partial<Preferences>, storage?: Storage): Preferences {
  const current = { ...readPreferences(storage), ...patch }
  const target = storageOrNull(storage)
  if (!target) return current
  try {
    target.setItem(LOCALE_KEY, current.locale)
    target.setItem(INTRO_KEY, current.introDisabled ? '1' : '0')
  } catch {
    // Private mode: the change applies for this session and is not remembered.
  }
  return current
}
