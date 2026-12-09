<script setup lang="ts">
/**
 * A modal in the Cashout language: a rack unit floating over the desk.
 *
 * Teleported to the body so it is never clipped by a panel's overflow, closed
 * by Escape, the close key or a click on the backdrop. Body scroll is left to
 * the inner region, so a long dialog keeps its title bar in place.
 */
import { onBeforeUnmount, onMounted } from 'vue'
import { useI18n } from 'vue-i18n'

withDefaults(defineProps<{
  title: string
  subtitle?: string
  /** Any CSS length; the panel never grows past the viewport. */
  width?: string
}>(), { subtitle: '', width: '560px' })

const emit = defineEmits<{ close: [] }>()
const { t } = useI18n()

function onKey(event: KeyboardEvent) {
  if (event.key === 'Escape') emit('close')
}
onMounted(() => window.addEventListener('keydown', onKey))
onBeforeUnmount(() => window.removeEventListener('keydown', onKey))
</script>

<template>
  <Teleport to="body">
    <div
      class="fixed inset-0 z-[150] flex items-center justify-center bg-black/60 p-4"
      @pointerdown.self="emit('close')"
    >
      <div class="card flex max-h-[85vh] w-full flex-col overflow-hidden" :style="{ maxWidth: width }">
        <header class="rack-strip flex shrink-0 items-center gap-2 px-3 py-2">
          <div class="min-w-0 flex-1">
            <h2 class="engraved truncate text-[11px] font-semibold uppercase tracking-wider text-text">{{ title }}</h2>
            <p v-if="subtitle" class="truncate text-[10px] text-text-faint">{{ subtitle }}</p>
          </div>
          <button type="button" class="key h-5 w-5 text-[10px]" :title="t('common.close')" @click="emit('close')">✕</button>
        </header>
        <div class="min-h-0 flex-1 overflow-y-auto p-3">
          <slot />
        </div>
        <footer v-if="$slots.footer" class="flex shrink-0 items-center justify-end gap-1 border-t border-border px-3 py-2">
          <slot name="footer" />
        </footer>
      </div>
    </div>
  </Teleport>
</template>
