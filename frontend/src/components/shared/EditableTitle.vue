<script setup lang="ts">
import { nextTick, ref } from 'vue'
import { useI18n } from 'vue-i18n'
import DawButton from './daw/DawButton.vue'

const { t } = useI18n()

const props = defineProps<{
  modelValue: string
  placeholder?: string
  editable?: boolean
}>()

const emit = defineEmits<{ rename: [title: string] }>()

const editing = ref(false)
const draft = ref('')
const inputEl = ref<HTMLInputElement | null>(null)

async function startEdit(): Promise<void> {
  draft.value = props.modelValue
  editing.value = true
  await nextTick()
  inputEl.value?.focus()
  inputEl.value?.select()
}

function commit(): void {
  editing.value = false
  const trimmed = draft.value.trim()
  if (trimmed && trimmed !== props.modelValue) emit('rename', trimmed)
}

function cancel(): void {
  editing.value = false
}
</script>

<template>
  <div class="flex min-w-0 items-center gap-1.5">
    <input
      v-if="editing"
      ref="inputEl"
      v-model="draft"
      type="text"
      class="well min-w-0 flex-1 px-1.5 py-0.5 text-sm font-medium text-text"
      :placeholder="placeholder"
      @keydown.enter="commit"
      @keydown.escape="cancel"
      @blur="commit"
      @click.stop
    />
    <template v-else>
      <p class="min-w-0 flex-1 truncate text-sm font-medium text-text">{{ modelValue || placeholder }}</p>
      <DawButton
        v-if="editable"
        variant="ghost"
        class="shrink-0"
        :title="t('common.rename')"
        @click.stop="startEdit"
      >✎</DawButton>
    </template>
  </div>
</template>
