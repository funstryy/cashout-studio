<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import * as stemsApi from '../../api/stems'
import type { StemsStatus } from '../../api/stems'
import WaveformPlayer from './WaveformPlayer.vue'
import MixerModal from './MixerModal.vue'
import DawButton from './daw/DawButton.vue'
import DawNotice from './daw/DawNotice.vue'
import type { ModelId } from '../../types'

const props = defineProps<{ trackId: number; title: string; lyrics: string; model: ModelId }>()
const { t } = useI18n()

const mixerOpen = ref(false)

const STEM_ORDER = ['vocals', 'drums', 'bass', 'other'] as const
const STEM_LABELS = computed<Record<string, string>>(() => ({
  vocals: t('library.stems.vocals'),
  drums: t('library.stems.drums'),
  bass: t('library.stems.bass'),
  other: t('library.stems.other'),
}))

const status = ref<StemsStatus['status']>('idle')
const error = ref<string | null>(null)
const stemUrls = ref<Record<string, string> | null>(null)
const expanded = ref(false)

let pollTimer: ReturnType<typeof setTimeout> | null = null

function applyStatus(s: StemsStatus) {
  status.value = s.status
  error.value = s.error
  stemUrls.value = s.stems
}

function clearPoll() {
  if (pollTimer != null) {
    clearTimeout(pollTimer)
    pollTimer = null
  }
}

function schedulePoll() {
  clearPoll()
  pollTimer = setTimeout(async () => {
    try {
      applyStatus(await stemsApi.getSeparationStatus(props.trackId))
    } catch {
      // transient network error - keep polling on the same schedule
    }
    if (status.value === 'queued' || status.value === 'running') schedulePoll()
  }, 2000)
}

async function start(force = false) {
  try {
    applyStatus(await stemsApi.startSeparation(props.trackId, force))
    expanded.value = true
  } catch (e) {
    status.value = 'failed'
    error.value = e instanceof Error ? e.message : String(e)
    return
  }
  schedulePoll()
}

async function cancel() {
  clearPoll()
  applyStatus(await stemsApi.cancelSeparation(props.trackId))
}

async function removeStems() {
  if (!window.confirm(t('stemsPanel.confirmDelete'))) return
  await stemsApi.deleteStems(props.trackId)
  status.value = 'idle'
  error.value = null
  stemUrls.value = null
}

function download(name: string, url: string) {
  const a = document.createElement('a')
  a.href = url
  a.download = `${name}_${props.trackId}.wav`
  a.click()
}

onMounted(async () => {
  try {
    applyStatus(await stemsApi.getSeparationStatus(props.trackId))
    if (status.value === 'queued' || status.value === 'running') schedulePoll()
  } catch {
    status.value = 'idle'
  }
})
onBeforeUnmount(clearPoll)
</script>

<template>
  <div class="card">
    <DawButton
      variant="ghost"
      class="w-full justify-between"
      @click="expanded = !expanded"
    >
      <span>{{ t('stemsPanel.title') }}</span>
      <span aria-hidden="true">{{ expanded ? '▾' : '▸' }}</span>
    </DawButton>

    <div v-if="expanded" class="space-y-2 border-t border-border/60 p-3">
      <DawButton
        v-if="status === 'idle' || status === 'failed' || status === 'cancelled'"
        variant="primary"
        @click="start(false)"
      >
        {{ t('stemsPanel.split') }}
      </DawButton>

      <div v-else-if="status === 'queued' || status === 'running'" class="space-y-1">
        <div class="meter-well h-2 w-full">
          <div class="meter-fill accent-gradient w-3/5 animate-pulse" style="color: var(--color-accent1)"></div>
        </div>
        <div class="flex items-center gap-2 text-xs text-text-dim">
          <span>{{ status === 'queued' ? t('stemsPanel.queued') : t('stemsPanel.running') }}</span>
          <DawButton variant="ghost" class="text-status-failed" @click="cancel">{{ t('stemsPanel.cancel') }}</DawButton>
        </div>
      </div>

      <DawNotice v-if="status === 'failed' && error" tone="error">{{ error }}</DawNotice>
      <DawNotice v-if="status === 'cancelled'" tone="info">{{ t('stemsPanel.cancelled') }}</DawNotice>

      <div v-if="status === 'done' && stemUrls" class="space-y-1.5">
        <div v-for="name in STEM_ORDER.filter((n) => stemUrls?.[n])" :key="name" class="space-y-1 rounded-sm border border-border/60 bg-panel p-2">
          <p class="text-xs text-text-dim">{{ STEM_LABELS[name] }}</p>
          <WaveformPlayer compact :src="stemUrls[name]" />
          <DawButton variant="ghost" class="text-accent1" @click="download(name, stemUrls![name])">{{ t('stemsPanel.download') }}</DawButton>
        </div>
        <div class="flex gap-2">
          <DawButton variant="primary" @click="start(true)">{{ t('stemsPanel.recreate') }}</DawButton>
          <DawButton @click="mixerOpen = true">{{ t('stemsPanel.mixer') }}</DawButton>
          <DawButton variant="danger" @click="removeStems">{{ t('stemsPanel.delete') }}</DawButton>
        </div>
      </div>
    </div>

    <MixerModal
      v-if="mixerOpen && stemUrls"
      :track-id="trackId"
      :stem-urls="stemUrls"
      :title="title"
      :lyrics="lyrics"
      :model="model"
      @close="mixerOpen = false"
    />
  </div>
</template>
