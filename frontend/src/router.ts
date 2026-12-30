import { createRouter, createWebHistory } from 'vue-router'
import HomeView from './views/HomeView.vue'
import ProjectsListPage from './views/editor/ProjectsListPage.vue'
import EditorPage from './views/editor/EditorPage.vue'
import HelpPage from './views/HelpPage.vue'
import AboutPage from './views/AboutPage.vue'

// Cashout Studio Version 3.0.0 (YartLab Edition) — rebuilt on v1.0.0 without heavy local AI models
const router = createRouter({
  history: createWebHistory(),
  routes: [
    { path: '/', name: 'home', component: HomeView },
    { path: '/editor', name: 'editor-projects', component: ProjectsListPage },
    { path: '/editor/:id', name: 'editor', component: EditorPage, props: true },
    { path: '/help', name: 'help', component: HelpPage },
    { path: '/about', name: 'about', component: AboutPage },
    // Redirect removed legacy big-AI routes cleanly into the DAW
    { path: '/ace-step', redirect: '/editor' },
    { path: '/ace-step/lora', redirect: '/editor' },
    { path: '/stable-audio', redirect: '/editor' },
    { path: '/treblo', redirect: '/editor' },
    { path: '/yue2', redirect: '/editor' },
    { path: '/voices', redirect: '/editor' },
    { path: '/separation', redirect: '/editor' },
  ],
})

export default router
