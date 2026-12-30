<script setup lang="ts">
import { ref, watchEffect } from 'vue'
import { useRouter } from 'vue-router'
import { useNavigationGuard } from './composables/useNavigationGuard'
import AppSidebar from './components/shared/AppSidebar.vue'
import FirstRunGate from './components/shared/FirstRunGate.vue'
import IntroSplash from './components/shared/IntroSplash.vue'
import FirstRunTour from './components/shared/FirstRunTour.vue'

useNavigationGuard(useRouter())

const ready = ref(false)
const introDone = ref(false)

watchEffect(() => {
  document.title = 'YartLab — Cashout Studio 3.0.0'
})
</script>

<template>
  <IntroSplash v-if="!introDone" @done="introDone = true" />
  <FirstRunTour v-if="introDone && ready" />
  <FirstRunGate @ready="ready = true" />
  <div v-if="ready" class="flex h-svh w-full overflow-hidden">
    <AppSidebar />
    <main class="flex min-w-0 flex-1 flex-col overflow-hidden">
      <router-view />
    </main>
  </div>
</template>
