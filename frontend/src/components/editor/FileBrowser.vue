<script setup lang="ts">
/**
 * The file browser.
 *
 * FL Studio keeps this on the right; it lives on the left here because the
 * studio already has a left rail and putting a second vertical panel on the
 * opposite side would sandwich the arrangement between two columns of
 * chrome. Same job either way: audition a sample without importing it, then
 * drag it where it goes.
 *
 * Only folders the user has allowed are reachable - see backend/browser.py.
 * A tree rooted at C:\\ is both a liability once the studio listens on a
 * network and useless for finding a kick.
 */
import { computed, onMounted, ref, watch } from 'vue'
import { useI18n } from 'vue-i18n'
import DawButton from '../shared/daw/DawButton.vue'
import { apiFetch, apiJson } from '../../api/http'

const props = withDefaults(
  defineProps<{
    /** Show the pick button without waiting for a hover, and call it
     *  something other than "add to the timeline". Reused contexts - the
     *  separation lab imports with this - need both. */
    alwaysShowPick?: boolean
    pickLabel?: string
  }>(),
  { alwaysShowPick: false, pickLabel: '' },
)

const emit = defineEmits<{
  /** Chosen for import - the page decides whether that means a new lane, a
   *  rack channel, or a clip at the playhead. */
  pick: [payload: { path: string; name: string }]
}>()

const { t } = useI18n()

interface Root {
  key: string
  label: string
  path: string
  removable: boolean
  exists: boolean
}

interface Entry {
  name: string
  path: string
  is_dir: boolean
  size: number
  kind: 'dir' | 'audio' | 'midi'
}

const roots = ref<Root[]>([])
const cwd = ref<string | null>(null)
const entries = ref<Entry[]>([])
const query = ref('')
const searching = ref(false)
const loading = ref(false)
const error = ref('')
const newRoot = ref('')
const previewing = ref<string | null>(null)
const previewEntry = ref<Entry | null>(null)
const browserTab = ref<'all' | 'starred' | 'folders'>('all')
const kindFilter = ref<'all' | 'audio' | 'midi'>('all')

const STARRED_KEY = 'cashout_browser_starred_v1'
const starred = ref<Entry[]>(loadStarred())

function loadStarred(): Entry[] {
  try {
    const raw = localStorage.getItem(STARRED_KEY)
    return raw ? (JSON.parse(raw) as Entry[]) : []
  } catch {
    return []
  }
}

function isStarred(path: string): boolean {
  return starred.value.some((s) => s.path === path)
}

function toggleStar(entry: Entry): void {
  if (isStarred(entry.path)) {
    starred.value = starred.value.filter((s) => s.path !== entry.path)
  } else {
    starred.value = [entry, ...starred.value]
  }
  try {
    localStorage.setItem(STARRED_KEY, JSON.stringify(starred.value))
  } catch {
    // Ignore storage quota issues.
  }
}

const filteredEntries = computed(() => {
  const source = browserTab.value === 'starred' ? starred.value : entries.value
  if (kindFilter.value === 'all') return source
  return source.filter((e) => e.is_dir || e.kind === kindFilter.value)
})

let audio: HTMLAudioElement | null = null
let searchTimer: number | undefined

/** Breadcrumbs, but only back as far as the root that contains this path -
 *  walking above it would offer a folder the API will refuse. */
const trail = computed(() => {
  if (!cwd.value) return []
  const root = roots.value.find((r) => cwd.value!.startsWith(r.path))
  if (!root) return []
  const rest = cwd.value.slice(root.path.length).split(/[\\/]/).filter(Boolean)
  const crumbs = [{ label: root.label, path: root.path }]
  let accumulated = root.path
  for (const part of rest) {
    accumulated = `${accumulated}\\${part}`
    crumbs.push({ label: part, path: accumulated })
  }
  return crumbs
})

async function loadRoots() {
  try {
    roots.value = (await apiFetch<{ roots: Root[] }>('/api/browser/roots')).roots
  } catch (err) {
    error.value = message(err)
  }
}

async function open(path: string) {
  loading.value = true
  error.value = ''
  searching.value = false
  query.value = ''
  try {
    const result = await apiFetch<{ path: string; entries: Entry[] }>(
      `/api/browser/list?path=${encodeURIComponent(path)}`,
    )
    cwd.value = result.path
    entries.value = result.entries
  } catch (err) {
    error.value = message(err)
  } finally {
    loading.value = false
  }
}

function message(err: unknown): string {
  return err instanceof Error ? err.message : String(err)
}

/** Debounced: this fires per keystroke and walks several folder trees. */
watch(query, (value) => {
  window.clearTimeout(searchTimer)
  if (value.trim().length < 2) {
    searching.value = false
    if (cwd.value) void open(cwd.value)
    return
  }
  searchTimer = window.setTimeout(async () => {
    loading.value = true
    try {
      const result = await apiFetch<{ entries: Entry[] }>(
        `/api/browser/search?q=${encodeURIComponent(value.trim())}`,
      )
      entries.value = result.entries
      searching.value = true
    } catch (err) {
      error.value = message(err)
    } finally {
      loading.value = false
    }
  }, 300)
})

/**
 * Click to audition, click again to stop.
 *
 * Nothing is imported by previewing - that is the point of a browser. The
 * file streams from the API rather than being copied into the library, so
 * hearing forty kicks does not leave forty tracks behind.
 */
function preview(entry: Entry) {
  if (entry.kind !== 'audio') return
  if (previewing.value === entry.path) {
    stopPreview()
    return
  }
  stopPreview()
  audio = new Audio(`/api/browser/file?path=${encodeURIComponent(entry.path)}`)
  audio.volume = 0.85
  audio.addEventListener('ended', stopPreview, { once: true })
  void audio.play().catch(stopPreview)
  previewing.value = entry.path
  previewEntry.value = entry
}

function stopPreview() {
  audio?.pause()
  audio = null
  previewing.value = null
}

function onDragStart(event: DragEvent, entry: Entry) {
  // Both formats: the studio's own drop targets read the JSON, and a plain
  // text path is what everything else understands.
  event.dataTransfer?.setData('application/x-cashout-file', JSON.stringify(entry))
  event.dataTransfer?.setData('text/plain', entry.path)
}

async function addRoot() {
  const path = newRoot.value.trim()
  if (!path) return
  try {
    roots.value = (await apiJson<{ roots: Root[] }>('/api/browser/roots', { path })).roots
    newRoot.value = ''
  } catch (err) {
    error.value = message(err)
  }
}

async function dropRoot(root: Root) {
  try {
    roots.value = (
      await apiFetch<{ roots: Root[] }>(`/api/browser/roots?path=${encodeURIComponent(root.path)}`, {
        method: 'DELETE',
      })
    ).roots
    if (cwd.value?.startsWith(root.path)) {
      cwd.value = null
      entries.value = []
    }
  } catch (err) {
    error.value = message(err)
  }
}

function sizeLabel(bytes: number): string {
  if (bytes >= 1_000_000) return `${(bytes / 1_000_000).toFixed(1)} MB`
  return `${Math.max(1, Math.round(bytes / 1000))} KB`
}

onMounted(loadRoots)
</script>

<template>
  <aside class="flex min-h-0 w-full flex-1 flex-col overflow-hidden bg-panel">
    <!-- Ableton-style top search & filter bar -->
    <header class="border-b border-border bg-panel-2 px-2 py-1.5">
      <div class="flex items-center gap-1">
        <input
          v-model="query"
          type="text"
          :placeholder="t('browser.search')"
          class="well min-w-0 flex-1 px-2 py-1 text-[11px] text-text"
        />
        <DawButton
          size="xs"
          :active="kindFilter === 'audio'"
          title="Filter audio"
          @click="kindFilter = kindFilter === 'audio' ? 'all' : 'audio'"
        >WAV</DawButton>
        <DawButton
          size="xs"
          :active="kindFilter === 'midi'"
          title="Filter MIDI"
          @click="kindFilter = kindFilter === 'midi' ? 'all' : 'midi'"
        >MID</DawButton>
      </div>
    </header>

    <!-- Ableton-style 2-column Browser: Collections & Places (left) + Content (right) -->
    <div class="flex min-h-0 flex-1">
      <!-- Left Places / Collections Sidebar -->
      <nav class="flex w-[98px] shrink-0 flex-col gap-2 overflow-y-auto border-r border-border bg-panel-2/40 p-1.5">
        <div>
          <p class="mb-1 px-1 text-[8px] font-bold uppercase tracking-wider text-text-faint">Collections</p>
          <div class="space-y-0.5">
            <DawButton
              variant="ghost"
              size="xs"
              class="w-full justify-start gap-1.5 px-1.5"
              :active="browserTab === 'all' && !cwd"
              @click="browserTab = 'all'; cwd = null; entries = []; query = ''"
            >
              <span class="h-1.5 w-1.5 rounded-full bg-accent1"></span>
              <span class="truncate">All</span>
            </DawButton>
            <DawButton
              variant="ghost"
              size="xs"
              class="w-full justify-start gap-1.5 px-1.5"
              :active="browserTab === 'starred'"
              @click="browserTab = 'starred'"
            >
              <span class="text-[9px] text-status-queued">★</span>
              <span class="truncate">Starred</span>
            </DawButton>
          </div>
        </div>

        <div class="border-t border-border/60 pt-1.5">
          <p class="mb-1 px-1 text-[8px] font-bold uppercase tracking-wider text-text-faint">Places</p>
          <ul class="space-y-0.5">
            <li v-for="root in roots" :key="root.key" class="group flex items-center">
              <DawButton
                variant="ghost"
                size="xs"
                class="min-w-0 flex-1 justify-start gap-1.5 px-1.5"
                :active="cwd?.startsWith(root.path) && browserTab === 'all'"
                @click="browserTab = 'all'; open(root.path)"
              >
                <span class="h-1.5 w-1.5 shrink-0 rounded-sm bg-accent2"></span>
                <span class="truncate">{{ root.label }}</span>
              </DawButton>
              <DawButton
                v-if="root.removable"
                variant="danger"
                size="xs"
                class="px-0.5 opacity-0 group-hover:opacity-100"
                :title="t('browser.removeFolder')"
                @click="dropRoot(root)"
              >✕</DawButton>
            </li>
          </ul>
        </div>
      </nav>

      <!-- Right Content List -->
      <div class="flex min-w-0 flex-1 flex-col overflow-hidden">
        <!-- Breadcrumbs -->
        <div v-if="trail.length && !searching && browserTab === 'all'" class="flex flex-wrap items-center gap-0.5 border-b border-border/50 bg-panel-2/30 px-2 py-1 text-[10px]">
          <template v-for="(crumb, index) in trail" :key="crumb.path">
            <DawButton variant="ghost" size="xs" class="truncate px-1" @click="open(crumb.path)">{{ crumb.label }}</DawButton>
            <span v-if="index < trail.length - 1" class="text-text-faint">/</span>
          </template>
        </div>

        <div class="min-h-0 flex-1 overflow-y-auto p-1">
          <p v-if="loading" class="px-2 py-2 text-[11px] text-text-faint">{{ t('common.loading') }}</p>
          <p v-else-if="error" class="px-2 py-2 text-[11px] text-status-failed">{{ error }}</p>

          <div v-else-if="!cwd && !searching && browserTab === 'all'" class="px-2 py-3 text-[11px] leading-relaxed text-text-faint">
            Select a folder under <span class="text-text-dim">Places</span> or type in the search bar to browse samples.
          </div>

          <ul v-else class="space-y-0.5">
            <li v-if="!filteredEntries.length" class="px-2 py-3 text-[11px] text-text-faint">
              {{ browserTab === 'starred' ? 'No starred items yet.' : (searching ? t('browser.noMatches') : t('browser.emptyFolder')) }}
            </li>
            <li
              v-for="entry in filteredEntries"
              :key="entry.path"
              class="group flex items-center gap-1 rounded px-1 py-0.5 transition-colors hover:bg-panel-2"
              :class="previewing === entry.path ? 'bg-panel-3 ring-1 ring-accent1/40' : ''"
              :draggable="!entry.is_dir"
              @dragstart="onDragStart($event, entry)"
            >
              <DawButton
                v-if="entry.is_dir"
                variant="ghost"
                size="xs"
                class="min-w-0 flex-1 justify-start gap-1"
                @click="browserTab = 'all'; open(entry.path)"
              >
                <span class="text-accent2">▸</span>
                <span class="truncate">{{ entry.name }}</span>
              </DawButton>

              <template v-else>
                <DawButton
                  size="xs"
                  class="w-4 shrink-0 px-0"
                  :active="previewing === entry.path"
                  :title="t('browser.preview')"
                  @click="preview(entry)"
                >{{ previewing === entry.path ? '■' : '▶' }}</DawButton>
                <span class="min-w-0 flex-1 truncate text-[10px] text-text-dim" :title="entry.path">
                  {{ entry.name }}
                </span>
                <DawButton
                  variant="ghost"
                  size="xs"
                  class="shrink-0 px-0.5"
                  :class="isStarred(entry.path) ? 'text-status-queued opacity-100' : 'opacity-0 group-hover:opacity-100'"
                  title="Star"
                  @click="toggleStar(entry)"
                >★</DawButton>
                <DawButton
                  size="xs"
                  class="shrink-0 px-1 transition-opacity"
                  :class="props.alwaysShowPick ? 'opacity-100' : 'opacity-0 group-hover:opacity-100'"
                  :active="props.alwaysShowPick"
                  :title="props.pickLabel || t('browser.add')"
                  @click="emit('pick', { path: entry.path, name: entry.name })"
                >+</DawButton>
              </template>
            </li>
          </ul>
        </div>
      </div>
    </div>

    <!-- Audition bar -->
    <div v-if="previewEntry" class="flex items-center gap-1.5 border-t border-border bg-panel-3/70 px-2 py-1">
      <DawButton
        size="xs"
        :active="Boolean(previewing)"
        @click="previewing ? stopPreview() : preview(previewEntry)"
      >{{ previewing ? '■' : '▶' }}</DawButton>
      <span class="min-w-0 flex-1 truncate text-[10px] font-medium text-text">{{ previewEntry.name }}</span>
      <span class="shrink-0 text-[9px] tabular-nums text-text-faint">{{ sizeLabel(previewEntry.size) }}</span>
      <DawButton
        variant="primary"
        size="xs"
        @click="emit('pick', { path: previewEntry.path, name: previewEntry.name })"
      >+ Add</DawButton>
    </div>

    <footer class="border-t border-border bg-panel-2/40 px-2 py-1.5">
      <div class="flex gap-1">
        <input
          v-model="newRoot"
          type="text"
          :placeholder="t('browser.addFolder')"
          class="well min-w-0 flex-1 px-1.5 py-0.5 text-[10px] text-text"
          @keyup.enter="addRoot"
        />
        <DawButton size="xs" @click="addRoot">+</DawButton>
      </div>
    </footer>
  </aside>
</template>
