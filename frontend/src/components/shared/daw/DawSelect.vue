<script setup lang="ts">
/** A select in the design system: recessed well, no browser chrome. */
defineProps<{ modelValue: string; options: { value: string; label: string }[]; disabled?: boolean }>()
const emit = defineEmits<{ 'update:modelValue': [value: string] }>()
</script>

<template>
  <select
    class="well min-w-0 px-1.5 py-1 text-[11px] text-text"
    :disabled="disabled"
    :value="modelValue"
    @change="emit('update:modelValue', ($event.target as HTMLSelectElement).value)"
  >
    <option v-for="option in options" :key="option.value" :value="option.value">{{ option.label }}</option>
  </select>
</template>
