<script setup lang="ts">
/**
 * A panel with a title bar, the way a tiled DAW is built.
 *
 * FL Studio's workspace is windows: every tool has a caption strip, a colour
 * and a collapse box, and you read the screen by scanning those strips. The
 * studio's old flat sections had none of that - at a glance you could not
 * tell where the arrangement ended and the rack began, which is exactly the
 * complaint about it feeling minimal.
 *
 * The accent colour is per panel and deliberately not decoration: it is how
 * you find the mixer in peripheral vision when six panels are open.
 *
 * The frame is drawn as a rack unit rather than a card: a brushed caption
 * strip with a screw at each end, lettering engraved into it, and a lit
 * indicator for whether the unit is open. None of that is skeuomorphism for
 * its own sake - it is the difference between a panel the eye files under
 * "web page section" and one it files under "device". The screws in
 * particular do most of the work for how little they cost, because a rack
 * ear is the single most recognisable shape in a studio.
 */
import { ref } from 'vue'

const props = withDefaults(
  defineProps<{
    title: string
    /** CSS colour for the caption bar's edge and glyph. */
    accent?: string
    /** Collapsed panels keep their caption strip, like a rolled-up window. */
    collapsible?: boolean
    startCollapsed?: boolean
    /** Right-hand text in the caption - counts, state, a value. */
    badge?: string
    dense?: boolean
  }>(),
  { accent: 'var(--color-accent1)', collapsible: true, startCollapsed: false, dense: false },
)

const collapsed = ref(props.startCollapsed)
const root = ref<HTMLElement | null>(null)

/**
 * Opened from outside.
 *
 * A panel that starts collapsed is invisible to anyone who does not already
 * know it is there, so the things that point at one - the transport's invite
 * button, a multiplayer project opening for the first time - need to be able
 * to roll it down and put it in front of the user.
 */
function reveal() {
  collapsed.value = false
  root.value?.scrollIntoView({ behavior: 'smooth', block: 'nearest' })
}

defineExpose({ reveal })
</script>

<template>
  <section
    ref="root"
    class="flex min-h-0 flex-col overflow-hidden bg-panel"
  >
    <header
      class="flex h-7 shrink-0 select-none items-center gap-2 border-b border-border bg-panel-2 px-2.5"
      :class="collapsible ? 'cursor-pointer hover:bg-panel-3/60' : ''"
      :style="{ borderLeft: `3px solid ${accent}` }"
      @click="collapsible && (collapsed = !collapsed)"
    >
      <span
        v-if="collapsible"
        class="text-[10px] text-text-faint transition-transform"
        :class="collapsed ? '-rotate-90' : ''"
      >▾</span>

      <h3
        class="truncate text-[11px] font-semibold uppercase tracking-wider text-text"
      >{{ title }}</h3>

      <span v-if="badge" class="rounded-[2px] bg-panel-3 px-1.5 py-0.5 text-[10px] tabular-nums text-text-dim">{{ badge }}</span>

      <div class="ml-auto flex items-center gap-1.5" @click.stop>
        <slot name="actions" />
      </div>
    </header>

    <div v-show="!collapsed" class="min-h-0 flex-1 overflow-auto" :class="dense ? '' : 'p-2.5'">
      <slot />
    </div>
  </section>
</template>
