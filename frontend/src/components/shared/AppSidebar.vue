<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import { useRoute } from 'vue-router'
import { setLocale, currentLocale, type LocaleCode } from '../../i18n'

const route = useRoute()
const { t } = useI18n()

const COLLAPSE_KEY = 'cashout_sidebar_collapsed'
const THEME_KEY = 'yartlab_cashout_v3_theme'

const collapsed = ref(readStorage(COLLAPSE_KEY) === '1')
const activeTheme = ref(readStorage(THEME_KEY) || 'ocean')

function readStorage(key: string): string | null {
  try {
    return localStorage.getItem(key)
  } catch {
    return null
  }
}

function toggleCollapsed() {
  collapsed.value = !collapsed.value
  try {
    localStorage.setItem(COLLAPSE_KEY, collapsed.value ? '1' : '0')
  } catch {
    // ignore
  }
}

interface ThemeDef {
  id: string
  label: string
  bg: string
  panel: string
  accent1: string
  accent2: string
}

const THEMES: ThemeDef[] = [
  { id: 'ocean', label: 'YartLab Ocean', bg: '#020B1F', panel: '#08205A', accent1: '#1FD8EE', accent2: '#38BDF8' },
  { id: 'cashout', label: 'Cashout Classic', bg: '#0b0e14', panel: '#141923', accent1: '#22d3ee', accent2: '#a855f7' },
  { id: 'grape', label: 'Grape Studio', bg: '#0b051a', panel: '#1e1044', accent1: '#c084fc', accent2: '#e879f9' },
  { id: 'forest', label: 'Forest Desk', bg: '#04140c', panel: '#0d3621', accent1: '#34d399', accent2: '#2dd4bf' },
  { id: 'ember', label: 'Ember Tape', bg: '#160703', panel: '#3d150a', accent1: '#fb923c', accent2: '#f59e0b' },
]

function applyTheme(id: string) {
  activeTheme.value = id
  const th = THEMES.find((x) => x.id === id) ?? THEMES[0]
  const root = document.documentElement
  root.style.setProperty('--color-bg', th.bg)
  root.style.setProperty('--color-panel', th.panel)
  root.style.setProperty('--color-accent1', th.accent1)
  root.style.setProperty('--color-accent2', th.accent2)
  try {
    localStorage.setItem(THEME_KEY, th.id)
  } catch {
    // ignore
  }
}

onMounted(() => {
  applyTheme(activeTheme.value)
})

interface NavItem {
  to: string
  label: string
  path: string
  match: string
}

const NAV: NavItem[] = [
  {
    to: '/',
    label: 'Library & Home',
    match: '^/$',
    path: 'M3 10.5 12 3l9 7.5V21a1 1 0 0 1-1 1h-5v-7H9v7H4a1 1 0 0 1-1-1z',
  },
  {
    to: '/editor',
    label: 'Studio DAW',
    match: '^/editor$',
    path: 'M4 6h2v12H4zm4 3h2v6H8zm4-5h2v16h-2zm4 4h2v8h-2zm4 3h2v2h-2z',
  },
  {
    to: '/editor/new',
    label: 'New Project',
    match: '^/editor/new',
    path: 'M12 5v14M5 12h14',
  },
]

const META_NAV: NavItem[] = [
  {
    to: '/help',
    label: 'Help & Shortcuts',
    match: '^/help',
    path: 'M12 2a10 10 0 1 0 0 20 10 10 0 0 0 0-20zm.9 15h-1.8v-1.8h1.8zm1.9-6.9-.8.8c-.6.6-1 1.1-1 2.1h-1.8v-.5c0-.7.4-1.4 1-2l1.1-1.2a1.8 1.8 0 1 0-3.1-1.3H8.4a3.6 3.6 0 1 1 6.4 2.1z',
  },
  {
    to: '/about',
    label: 'About v3.0.0',
    match: '^/about',
    path: 'M12 2a10 10 0 1 0 0 20 10 10 0 0 0 0-20zm1 15h-2v-6h2zm0-8h-2V7h2z',
  },
]

function isActive(item: NavItem): boolean {
  return new RegExp(item.match).test(route.path)
}

const LOCALES: { code: LocaleCode; label: string }[] = [
  { code: 'en', label: 'English' },
  { code: 'ru', label: 'Русский' },
]

function onLocaleChange(e: Event) {
  setLocale((e.target as HTMLSelectElement).value as LocaleCode)
}
</script>

<template>
  <aside
    class="sidebar-rail sticky top-0 z-40 flex h-svh shrink-0 flex-col transition-[width] duration-200"
    :class="collapsed ? 'w-14' : 'w-52'"
  >
    <!-- Brand -->
    <router-link
      to="/"
      class="rack-strip flex shrink-0 items-center gap-2.5 px-2.5 py-2.5 text-text"
      :title="collapsed ? 'YartLab · Cashout Studio 3.0.0' : undefined"
    >
      <img src="/yartlab-mark.png" alt="YartLab" class="h-7 w-7 shrink-0 rounded-sm object-contain" />
      <span v-if="!collapsed" class="flex min-w-0 flex-col leading-tight">
        <span class="engraved truncate text-[12px] font-bold uppercase tracking-wide">
          Yart<span style="color: var(--color-accent1)">Lab</span>
        </span>
        <span class="truncate text-[9px] uppercase tracking-[0.08em] text-text-faint">
          Cashout Studio 3.0.0
        </span>
      </span>
    </router-link>

    <!-- Clean DAW Destinations (no heavy local AI tabs) -->
    <nav class="mt-2 flex min-h-0 flex-1 flex-col gap-1 overflow-y-auto px-1.5">
      <router-link
        v-for="item in NAV"
        :key="item.to"
        :to="item.to"
        :title="collapsed ? item.label : undefined"
        class="nav-slot group relative flex items-center gap-2.5 px-2.5 py-1.5 text-[13px]"
        :class="isActive(item) ? 'nav-slot-on text-text' : 'text-text-dim hover:text-text'"
      >
        <span
          v-if="isActive(item)"
          class="absolute left-0 top-1/2 h-4 w-[2px] -translate-y-1/2 bg-accent1"
          style="box-shadow: 0 0 6px var(--color-accent1)"
        ></span>
        <svg viewBox="0 0 24 24" class="h-[18px] w-[18px] shrink-0" aria-hidden="true">
          <path
            :d="item.path"
            :fill="item.to === '/editor/new' ? 'none' : (isActive(item) ? 'var(--color-accent1)' : 'currentColor')"
            :stroke="item.to === '/editor/new' ? (isActive(item) ? 'var(--color-accent1)' : 'currentColor') : 'none'"
            stroke-width="2.2"
            stroke-linecap="round"
          />
        </svg>
        <span v-if="!collapsed" class="truncate">{{ item.label }}</span>
      </router-link>
    </nav>

    <!-- Theme Switcher (WitAnE-inspired palettes + Cashout Classic) -->
    <div v-if="!collapsed" class="divider-engraved px-2 py-2 space-y-1.5">
      <p class="engraved px-1 text-[9px] font-semibold uppercase text-text-faint">Studio Theme</p>
      <div class="grid grid-cols-5 gap-1">
        <button
          v-for="th in THEMES"
          :key="th.id"
          type="button"
          :title="th.label"
          class="h-5 rounded border transition cursor-pointer"
          :style="{
            background: `linear-gradient(135deg, ${th.panel} 55%, ${th.accent1} 55%)`,
            borderColor: activeTheme === th.id ? '#ffffff' : 'rgba(255,255,255,0.2)',
          }"
          @click="applyTheme(th.id)"
        />
      </div>
    </div>

    <div class="divider-engraved flex flex-col gap-px px-1.5 pt-1.5">
      <router-link
        v-for="item in META_NAV"
        :key="item.to"
        :to="item.to"
        :title="collapsed ? item.label : undefined"
        class="nav-slot relative flex items-center gap-2.5 px-2.5 py-1 text-[12px]"
        :class="isActive(item) ? 'nav-slot-on text-text' : 'text-text-dim hover:text-text'"
      >
        <span
          v-if="isActive(item)"
          class="absolute left-0 top-1/2 h-4 w-[2px] -translate-y-1/2 bg-accent1"
          style="box-shadow: 0 0 6px var(--color-accent1)"
        ></span>
        <svg viewBox="0 0 24 24" class="h-4 w-4 shrink-0" aria-hidden="true">
          <path :d="item.path" :fill="isActive(item) ? 'var(--color-accent1)' : 'currentColor'" />
        </svg>
        <span v-if="!collapsed" class="truncate">{{ item.label }}</span>
      </router-link>
    </div>

    <!-- Footer -->
    <div class="divider-engraved flex items-center gap-1 px-2 py-2">
      <select
        v-if="!collapsed"
        :value="currentLocale()"
        class="well min-w-0 flex-1 px-1.5 py-1 text-[11px] text-text-dim"
        @change="onLocaleChange"
      >
        <option v-for="locale in LOCALES" :key="locale.code" :value="locale.code">{{ locale.label }}</option>
      </select>
      <button
        type="button"
        class="key p-1.5"
        :title="collapsed ? t('nav.expand') : t('nav.collapse')"
        @click="toggleCollapsed"
      >
        <svg viewBox="0 0 24 24" class="h-4 w-4" aria-hidden="true">
          <path
            :d="collapsed ? 'm9 6 6 6-6 6' : 'm15 6-6 6 6 6'"
            fill="none"
            stroke="currentColor"
            stroke-width="2"
            stroke-linecap="round"
            stroke-linejoin="round"
          />
        </svg>
      </button>
    </div>
  </aside>
</template>

<style scoped>
.sidebar-rail {
  background:
    linear-gradient(90deg,
      color-mix(in oklab, #fff 3.5%, var(--color-panel)) 0%,
      var(--color-panel) 45%,
      color-mix(in oklab, #000 30%, var(--color-panel)) 100%);
  border-right: 1px solid #000;
  box-shadow:
    inset -1px 0 0 rgba(255, 255, 255, 0.04),
    2px 0 8px -4px rgba(0, 0, 0, 0.9);
}

.nav-slot {
  border-radius: var(--radius);
  transition: background 0.1s ease, box-shadow 0.1s ease, color 0.1s ease;
}

.nav-slot:hover {
  background: rgba(0, 0, 0, 0.3);
  box-shadow: inset 0 1px 2px rgba(0, 0, 0, 0.6);
}

.nav-slot-on {
  background:
    linear-gradient(180deg,
      color-mix(in oklab, var(--color-accent1) 14%, #050a10) 0%,
      color-mix(in oklab, var(--color-accent1) 6%, #050a10) 100%);
  box-shadow:
    inset 0 1px 3px rgba(0, 0, 0, 0.8),
    inset 0 -1px 0 rgba(255, 255, 255, 0.05);
}
</style>
