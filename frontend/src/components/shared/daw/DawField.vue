<script setup lang="ts">
/** A labelled row of the design system: caption, control, optional hint. */
defineProps<{ label: string; hint?: string }>()
</script>

<template>
  <label class="flex flex-col gap-0.5 py-1">
    <span class="flex items-baseline justify-between gap-2">
      <span class="engraved text-[9px] uppercase tracking-wider text-text-faint">{{ label }}</span>
      <slot name="value" />
    </span>
    <slot />
    <span v-if="hint" class="text-[9px] leading-snug text-text-faint">{{ hint }}</span>
  </label>
</template>
