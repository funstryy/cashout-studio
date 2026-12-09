/**
 * Which edition is installed, and therefore which destinations exist.
 *
 * Fails open: if the backend cannot be reached, or is an older build with no
 * /api/edition, this reports Complete. Hiding features because a request
 * failed would be a worse bug than showing a tab that has no engine behind
 * it, and the engine's own "not installed" message is the honest one.
 */
import { defineStore } from 'pinia'
import { getEdition } from '../api/edition'
import type { EditionId, EditionInfo } from '../api/edition'

export const useEditionStore = defineStore('edition', {
  state: () => ({
    info: null as EditionInfo | null,
    loading: null as Promise<void> | null,
  }),
  getters: {
    edition: (state): EditionId => state.info?.edition ?? 'complete',
    label: (state): string => state.info?.label ?? 'Cashout Studio Complete',
    /** Unknown features are treated as present, for the same fail-open reason. */
    has: (state) => (feature: string): boolean =>
      state.info ? state.info.features.includes(feature) : true,
  },
  actions: {
    async load() {
      if (this.info) return
      if (this.loading) return this.loading
      this.loading = (async () => {
        try {
          this.info = await getEdition()
        } catch {
          // Leave info null: the getters already default to Complete.
        } finally {
          this.loading = null
        }
      })()
      return this.loading
    },
  },
})
