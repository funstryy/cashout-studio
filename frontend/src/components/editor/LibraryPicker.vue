<script setup lang="ts">
import { onMounted, ref, computed } from 'vue'
import { useI18n } from 'vue-i18n'
import * as tracksApi from '../../api/tracks'
import type { SavedTrack } from '../../api/tracks'
import DawDialog from '../shared/daw/DawDialog.vue'
import DawButton from '../shared/daw/DawButton.vue'
import DawNotice from '../shared/daw/DawNotice.vue'

const { t } = useI18n()

const emit = defineEmits<{
  pick: [payload: { sourceUrl: string; sourceLabel: string }]
  close: []
}>()

const tracks = ref<SavedTrack[]>([])
const loading = ref(true)
const error = ref<string | null>(null)

onMounted(async () => {
  try {
    tracks.value = await tracksApi.listTracks()
  } catch (e) {
    error.value = e instanceof Error ? e.message : String(e)
  } finally {
    loading.value = false
  }
})

const STEM_LABELS = computed<Record<string, string>>(() => ({
  vocals: t('library.stems.vocals'),
  drums: t('library.stems.drums'),
  bass: t('library.stems.bass'),
  other: t('library.stems.other'),
}))

function pick(sourceUrl: string, sourceLabel: string) {
  emit('pick', { sourceUrl, sourceLabel })
}
const uploading = ref(false)
const fileInput = ref<HTMLInputElement | null>(null)

async function onFileSelected(event: Event) {
  const input = event.target as HTMLInputElement
  const file = input.files?.[0]
  if (!file) return
  uploading.value = true
  error.value = null
  try {
    const uploaded = await tracksApi.uploadTrack(file)
    tracks.value.unshift(uploaded)
    pick(uploaded.audio_url, uploaded.title || file.name)
  } catch (e) {
    error.value = e instanceof Error ? e.message : String(e)
  } finally {
    uploading.value = false
    if (fileInput.value) fileInput.value.value = ''
  }
}
</script>

<template>
  <DawDialog :title="t('library.title')" width="560px" @close="emit('close')">
    <div class="flex items-center justify-between border-b border-border/60 pb-2">
      <span class="text-xs text-text-dim">{{ t('library.orUpload') }}</span>
      <input
        ref="fileInput"
        type="file"
        accept="audio/wav,audio/mp3,audio/mpeg,audio/flac,audio/ogg,audio/aac"
        class="hidden"
        @change="onFileSelected"
      />
      <DawButton :disabled="uploading" @click="fileInput?.click()">
        {{ uploading ? t('common.loading') : t('library.uploadFile') }}
      </DawButton>
    </div>

    <p v-if="loading" class="mt-3 text-xs text-text-dim">{{ t('common.loading') }}</p>
    <DawNotice v-else-if="error" class="mt-3" tone="error">{{ error }}</DawNotice>
    <p v-else-if="tracks.length === 0" class="mt-3 text-xs text-text-dim">{{ t('library.noTracks') }}</p>

    <div v-else class="mt-3 space-y-2">
      <div v-for="trk in tracks" :key="trk.id" class="card p-2">
        <p class="truncate text-xs font-medium text-text">{{ trk.title || t('library.untitled') }}</p>
        <div class="mt-1 flex flex-wrap gap-1.5">
          <DawButton variant="primary" @click="pick(trk.audio_url, trk.title || t('library.trackFallback'))">
            {{ t('library.fullMix') }}
          </DawButton>
          <DawButton
            v-for="name in Object.keys(trk.stems || {})"
            :key="name"
            @click="pick(trk.stems![name], `${trk.title || t('library.trackFallback')} · ${STEM_LABELS[name] || name}`)"
          >
            {{ STEM_LABELS[name] || name }}
          </DawButton>
        </div>
      </div>
    </div>
  </DawDialog>
</template>
