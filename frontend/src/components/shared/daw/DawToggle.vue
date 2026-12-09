<script setup lang="ts">
/** A latching switch: the cap is lit by its lamp when on. */
defineProps<{ modelValue: boolean; label: string; accent?: string; disabled?: boolean }>()
const emit = defineEmits<{ 'update:modelValue': [value: boolean] }>()
</script>

<template>
  <button
    type="button"
    class="key flex items-center gap-1.5 px-2 py-1 text-[10px]"
    :class="modelValue ? 'key-on' : ''"
    :style="accent ? { '--key-accent': accent } : undefined"
    :disabled="disabled"
    :aria-pressed="modelValue"
    @click="emit('update:modelValue', !modelValue)"
  >
    <span
      class="led h-[5px] w-[5px] shrink-0"
      :class="modelValue ? 'bg-current' : 'bg-panel-3 text-transparent'"
    ></span>
    {{ label }}
  </button>
</template>
