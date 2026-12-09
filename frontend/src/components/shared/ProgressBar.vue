<script setup lang="ts">
defineProps<{ value: number }>()
</script>

<template>
  <div class="meter-well h-2 w-full">
    <div
      class="meter-fill accent-gradient transition-[width] duration-300"
      :style="{ width: Math.min(100, Math.max(0, value)) + '%', color: 'var(--color-accent1)' }"
    ></div>
  </div>
</template>
