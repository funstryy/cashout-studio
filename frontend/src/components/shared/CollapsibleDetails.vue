<script setup lang="ts">
withDefaults(defineProps<{ summary: string; open?: boolean }>(), { open: false })
</script>

<template>
  <details class="inset p-3" :open="open">
    <summary class="engraved cursor-pointer select-none text-[11px] font-medium uppercase tracking-wider text-text-dim">{{ summary }}</summary>
    <div class="mt-3 space-y-3">
      <slot />
    </div>
  </details>
</template>
