<script setup lang="ts">
/**
 * The Help surface, on the shared dialog.
 *
 * It keeps its slot (the FAQ content belongs to the page) and gives up its
 * own backdrop, escape handling and close button to DawDialog, so every
 * dialog in the app closes the same way and looks the same.
 */
import DawDialog from './daw/DawDialog.vue'

defineProps<{ open: boolean; title: string }>()
const emit = defineEmits<{ close: [] }>()
</script>

<template>
  <DawDialog v-if="open" :title="title" width="720px" @close="emit('close')">
    <div class="space-y-3 text-sm leading-relaxed text-text-dim">
      <slot />
    </div>
  </DawDialog>
</template>
