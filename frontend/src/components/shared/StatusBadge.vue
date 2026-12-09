<script setup lang="ts">
import { useI18n } from 'vue-i18n'
import type { JobStatus } from '../../types'

defineProps<{ status: JobStatus }>()

const { t } = useI18n()

const LABEL_KEYS: Record<JobStatus, string> = {
  queued: 'jobStatus.queued',
  running: 'jobStatus.running',
  done: 'jobStatus.done',
  failed: 'jobStatus.failed',
  cancelled: 'jobStatus.cancelled',
}
const COLORS: Record<JobStatus, string> = {
  queued: 'text-status-queued',
  running: 'text-status-running',
  done: 'text-status-done',
  failed: 'text-status-failed',
  cancelled: 'text-status-cancelled',
}
</script>

<template>
  <span
    class="inline-flex items-center gap-1.5 rounded-sm border border-border bg-panel-2/60 px-1.5 py-0.5 text-[10px] font-medium uppercase tracking-wider"
    :class="COLORS[status]"
  >
    <span class="led h-[5px] w-[5px] bg-current"></span>
    {{ t(LABEL_KEYS[status]) }}
  </span>
</template>
