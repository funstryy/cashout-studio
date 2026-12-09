<script setup lang="ts">
/**
 * A status notice in the Cashout language: a recessed strip with a lit lamp,
 * not a rounded web alert.
 *
 * `tone` picks both the lamp colour and the border tint. `dismiss` is only
 * offered when the caller passes something to do with it, so a notice that
 * must be read cannot be clicked away by accident.
 */
withDefaults(defineProps<{
  tone?: 'error' | 'warning' | 'success' | 'info'
  title?: string
  dismissible?: boolean
}>(), { tone: 'info', title: '', dismissible: false })

defineEmits<{ dismiss: [] }>()

const TONES = {
  error: { lamp: 'var(--color-status-failed)', border: 'border-status-failed/40', text: 'text-status-failed' },
  warning: { lamp: 'var(--color-status-queued)', border: 'border-status-queued/40', text: 'text-status-queued' },
  success: { lamp: 'var(--color-status-done)', border: 'border-status-done/40', text: 'text-status-done' },
  info: { lamp: 'var(--color-accent2)', border: 'border-border', text: 'text-text-dim' },
} as const
</script>

<template>
  <div
    class="flex items-start gap-2 rounded-sm border bg-panel-2/50 px-2 py-1.5 text-[11px] leading-snug"
    :class="[TONES[tone].border, TONES[tone].text]"
    role="status"
  >
    <span
      class="led mt-1 h-[5px] w-[5px] shrink-0"
      :style="{ background: TONES[tone].lamp, color: TONES[tone].lamp }"
    ></span>
    <div class="min-w-0 flex-1">
      <p v-if="title" class="font-medium text-text">{{ title }}</p>
      <div class="min-w-0 break-words"><slot /></div>
    </div>
    <button
      v-if="dismissible"
      type="button"
      class="shrink-0 px-1 text-[10px] text-text-faint hover:text-text"
      @click="$emit('dismiss')"
    >✕</button>
  </div>
</template>
