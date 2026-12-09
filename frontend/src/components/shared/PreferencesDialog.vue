<script setup lang="ts">
/**
 * Preferences, built from the design-system primitives.
 *
 * Only settings that already take effect are here: the language changes
 * immediately, and the intro switch is read at the next launch (the intro
 * itself is never removed). Both are stored under the keys the rest of the
 * application already reads.
 */
import { ref } from 'vue'
import { useI18n } from 'vue-i18n'
import DawDialog from './daw/DawDialog.vue'
import DawField from './daw/DawField.vue'
import DawSelect from './daw/DawSelect.vue'
import DawToggle from './daw/DawToggle.vue'
import DawButton from './daw/DawButton.vue'
import { setLocale } from '../../i18n'
import { readPreferences, writePreferences } from '../../preferences'
import { useEditionStore } from '../../stores/edition'

const emit = defineEmits<{ close: [] }>()
const { t } = useI18n()
const edition = useEditionStore()

const initial = readPreferences()
const locale = ref(initial.locale)
const introDisabled = ref(initial.introDisabled)

function onLocale(value: string): void {
  locale.value = value === 'ru' ? 'ru' : 'en'
  setLocale(locale.value)
  writePreferences({ locale: locale.value })
}

function onIntro(value: boolean): void {
  introDisabled.value = value
  writePreferences({ introDisabled: value })
}
</script>

<template>
  <DawDialog :title="t('preferences.title')" :subtitle="t('preferences.subtitle')" width="460px" @close="emit('close')">
    <DawField :label="t('preferences.language')" :hint="t('preferences.languageHint')">
      <DawSelect
        :model-value="locale"
        :options="[{ value: 'en', label: 'English' }, { value: 'ru', label: 'Русский' }]"
        @update:model-value="onLocale"
      />
    </DawField>

    <DawField :label="t('preferences.intro')" :hint="t('preferences.introHint')">
      <DawToggle
        :model-value="introDisabled"
        :label="introDisabled ? t('preferences.introOff') : t('preferences.introOn')"
        @update:model-value="onIntro"
      />
    </DawField>

    <DawField :label="t('preferences.edition')" :hint="t('preferences.editionHint')">
      <p class="text-[11px] text-text-dim">{{ edition.label }}</p>
    </DawField>

    <template #footer>
      <DawButton @click="emit('close')">{{ t('preferences.close') }}</DawButton>
    </template>
  </DawDialog>
</template>
