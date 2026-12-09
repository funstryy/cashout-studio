<script setup lang="ts">
/**
 * The one button of the Cashout design system.
 *
 * `key` is the moulded console cap (the default), `primary` the single lit
 * action, `ghost` a bare text action and `danger` a destructive one. The
 * variants are props rather than a hundred local class strings, so a change
 * to the control language happens here once.
 */
withDefaults(defineProps<{
  variant?: 'key' | 'primary' | 'ghost' | 'danger'
  active?: boolean
  disabled?: boolean
  title?: string
  accent?: string
}>(), {
  variant: 'key',
  active: false,
  disabled: false,
  title: '',
  accent: '',
})

defineEmits<{ click: [event: MouseEvent] }>()
</script>

<template>
  <button
    type="button"
    :disabled="disabled"
    :title="title || undefined"
    class="inline-flex items-center justify-center gap-1 whitespace-nowrap text-[11px] font-medium transition-colors disabled:cursor-default disabled:opacity-40"
    :class="[
      variant === 'primary' ? 'accent-gradient px-2.5 py-1'
        : variant === 'danger' ? 'key px-2 py-1 text-status-failed'
        : variant === 'ghost' ? 'px-1.5 py-0.5 text-text-dim hover:text-text'
        : 'key px-2 py-1',
      active ? 'key-on' : '',
    ]"
    :style="accent ? { '--key-accent': accent } : undefined"
    @click="$emit('click', $event)"
  >
    <slot />
  </button>
</template>
