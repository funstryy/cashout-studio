<script setup lang="ts">
import DawButton from './daw/DawButton.vue'

export interface ChipOption {
  value: string | number
  label: string
  disabled?: boolean
}

const props = defineProps<{
  modelValue: string | number | (string | number)[]
  options: ChipOption[]
  multiple?: boolean
}>()
const emit = defineEmits<{ 'update:modelValue': [value: string | number | (string | number)[]] }>()

function isActive(value: string | number): boolean {
  if (props.multiple) return Array.isArray(props.modelValue) && props.modelValue.includes(value)
  return props.modelValue === value
}

function onClick(value: string | number) {
  if (props.multiple) {
    const current = Array.isArray(props.modelValue) ? [...props.modelValue] : []
    const idx = current.indexOf(value)
    if (idx >= 0) current.splice(idx, 1)
    else current.push(value)
    emit('update:modelValue', current)
  } else {
    emit('update:modelValue', value)
  }
}
</script>

<template>
  <div class="flex flex-wrap gap-1">
    <DawButton
      v-for="opt in options"
      :key="opt.value"
      :disabled="opt.disabled"
      :active="isActive(opt.value)"
      @click="onClick(opt.value)"
    >{{ opt.label }}</DawButton>
  </div>
</template>
