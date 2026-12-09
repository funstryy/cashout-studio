<script setup lang="ts">
import { useI18n } from 'vue-i18n'
import { MODEL_LABELS, useModelSwitch } from '../../composables/useModelSwitch'
import type { ModelId, ModelRuntimeStatus } from '../../types'
import DawButton from './daw/DawButton.vue'
import DawNotice from './daw/DawNotice.vue'

const props = defineProps<{ modelId: ModelId; status: ModelRuntimeStatus; error: string | null }>()
const { t } = useI18n()
const { selectModel } = useModelSwitch()

async function start() {
  try {
    await selectModel(props.modelId)
  } catch {
    // orchestrator.switchError is already surfaced in the header.
  }
}
</script>

<template>
  <div class="card mx-auto max-w-xl p-8 text-center">
    <p v-if="status === 'starting'" class="text-sm text-text-dim">
      <span class="mr-2 inline-block h-4 w-4 animate-spin rounded-full border-2 border-accent1 border-t-transparent align-middle"></span>
      {{ t('offlineBanner.starting', { model: MODEL_LABELS[modelId] }) }}
    </p>
    <p v-else-if="status === 'stopping'" class="text-sm text-text-dim">{{ t('offlineBanner.stopping', { model: MODEL_LABELS[modelId] }) }}</p>
    <template v-else>
      <p class="text-sm text-text-dim">{{ t('offlineBanner.notRunning', { model: MODEL_LABELS[modelId] }) }}</p>
      <DawNotice v-if="status === 'error' && error" class="mt-3 text-left" tone="error">{{ error }}</DawNotice>
      <DawButton variant="primary" class="mt-4" @click="start">{{ t('offlineBanner.start', { model: MODEL_LABELS[modelId] }) }}</DawButton>
    </template>
  </div>
</template>
