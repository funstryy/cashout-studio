<script setup lang="ts">
import { useI18n } from 'vue-i18n'
import DawButton from './daw/DawButton.vue'
import type { DatePreset, SortOrder } from '../../composables/useDateFilterSort'

const { t } = useI18n()

const props = defineProps<{
  sortOrder: SortOrder
  dateFrom: string
  dateTo: string
  isFiltered: boolean
  visibleCount: number
  totalCount: number
  activePreset?: DatePreset | null
}>()

const emit = defineEmits<{
  'update:sortOrder': [value: SortOrder]
  'update:dateFrom': [value: string]
  'update:dateTo': [value: string]
  preset: [value: DatePreset]
  reset: []
}>()

const PRESETS: { value: DatePreset; labelKey: string }[] = [
  { value: 'today', labelKey: 'filterSort.today' },
  { value: '7d', labelKey: 'filterSort.days7' },
  { value: '30d', labelKey: 'filterSort.days30' },
  { value: 'all', labelKey: 'filterSort.all' },
]
</script>

<template>
  <div class="card flex flex-wrap items-center gap-x-3 gap-y-2 px-3 py-2 text-xs">
    <div class="flex items-center gap-1">
      <DawButton :active="sortOrder === 'newest'" @click="emit('update:sortOrder', 'newest')">
        {{ t('filterSort.newest') }}
      </DawButton>
      <DawButton :active="sortOrder === 'oldest'" @click="emit('update:sortOrder', 'oldest')">
        {{ t('filterSort.oldest') }}
      </DawButton>
    </div>

    <div class="flex items-center gap-1.5">
      <input
        type="date"
        :value="dateFrom"
        class="well px-1.5 py-1 text-text"
        @change="emit('update:dateFrom', ($event.target as HTMLInputElement).value)"
      />
      <span class="text-text-dim">–</span>
      <input
        type="date"
        :value="dateTo"
        class="well px-1.5 py-1 text-text"
        @change="emit('update:dateTo', ($event.target as HTMLInputElement).value)"
      />
    </div>

    <div class="flex items-center gap-1">
      <DawButton
        v-for="p in PRESETS"
        :key="p.value"
        :active="activePreset === p.value"
        @click="emit('preset', p.value)"
      >
        {{ t(p.labelKey) }}
      </DawButton>
    </div>

    <div class="ml-auto flex items-center gap-2 text-text-dim">
      <span>{{ isFiltered ? t('filterSort.shownOf', { shown: visibleCount, total: totalCount }) : t('filterSort.total', { total: totalCount }) }}</span>
      <DawButton v-if="isFiltered" variant="ghost" class="text-accent1" @click="emit('reset')">{{ t('filterSort.reset') }}</DawButton>
    </div>
  </div>
</template>
