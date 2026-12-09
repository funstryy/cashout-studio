<script setup lang="ts">
/**
 * A rack-unit panel: caption strip with a lit lamp, then the body.
 *
 * About, Help and the settings screens were each rebuilding this header by
 * hand. One component means the lamp, the engraving and the border cannot
 * drift apart between them.
 */
withDefaults(defineProps<{
  title: string
  accent?: string
  /** The body's own padding, for panels whose content manages it. */
  bodyClass?: string
}>(), { accent: 'var(--color-accent1)', bodyClass: '' })
</script>

<template>
  <section class="card">
    <header class="rack-strip flex items-center gap-1.5 px-2.5 py-1.5">
      <span
        class="led h-[5px] w-[5px] shrink-0"
        :style="{ background: accent, color: accent }"
      ></span>
      <h2 class="engraved min-w-0 truncate text-[10px] font-semibold uppercase" :style="{ color: accent }">
        {{ title }}
      </h2>
      <span class="ml-auto flex items-center gap-1"><slot name="actions" /></span>
    </header>
    <div :class="bodyClass"><slot /></div>
  </section>
</template>
