<!-- The main window: sections in a sidebar (with the device line and the demo
     switch at its foot), a toolbar in the title bar with the connection and
     the language, and the open section. -->
<script setup lang="ts">
import { computed, onMounted, onBeforeUnmount } from "vue";
import { Activity, AudioWaveform, Cpu, Gauge, Globe, LayoutGrid, ListChecks, BatteryMedium, Zap } from "lucide-vue-next";
import { SECTIONS, store, setSection, sectionTitle, setLang, connected, type Section } from "./store";
import { languages, lang, t } from "./i18n";
import { api } from "./api";
import Badge from "./components/Badge.vue";
import Switch from "./components/Switch.vue";
import Toasts from "./components/Toasts.vue";
import Dmm from "./sections/Dmm.vue";
import Scope from "./sections/Scope.vue";
import Generator from "./sections/Generator.vue";
import FrontPanel from "./sections/FrontPanel.vue";
import Tests from "./sections/Tests.vue";
import System from "./sections/System.vue";

const icons: Record<Section, unknown> = {
  dmm: Gauge,
  scope: Activity,
  gen: AudioWaveform,
  panel: LayoutGrid,
  tests: ListChecks,
  system: Cpu,
};
const views: Record<Section, unknown> = { dmm: Dmm, scope: Scope, gen: Generator, panel: FrontPanel, tests: Tests, system: System };
const accent = computed(() => SECTIONS.find((s) => s.id === store.section)?.accent);
const isMac = navigator.userAgent.includes("Mac");
const demo = computed({
  get: () => !!store.state?.demo,
  set: (v: boolean) => api.setDemo(v),
});

// ⌘1…⌘6 / Ctrl+1…6
function keys(e: KeyboardEvent) {
  if (!(e.metaKey || e.ctrlKey)) return;
  const i = Number(e.key) - 1;
  if (i >= 0 && i < SECTIONS.length) {
    setSection(SECTIONS[i].id);
    e.preventDefault();
  }
}
onMounted(() => window.addEventListener("keydown", keys));
onBeforeUnmount(() => window.removeEventListener("keydown", keys));
</script>

<template>
  <div class="window" :class="{ mac: isMac }" :style="{ '--accent': accent }">
    <aside class="sidebar" data-tauri-drag-region>
      <nav>
        <button
          v-for="s in SECTIONS"
          :key="s.id"
          class="item"
          :class="{ on: store.section === s.id }"
          :style="{ '--c': s.accent }"
          @click="setSection(s.id)"
        >
          <component :is="icons[s.id]" :size="16" :stroke-width="1.8" class="icon" />
          <span>{{ sectionTitle(s.id) }}</span>
        </button>
      </nav>
      <div class="spacer" data-tauri-drag-region />
      <footer>
        <template v-if="store.state?.idn">
          <div class="model">{{ store.state.idn.model }} {{ store.state.idn.hw }}</div>
          <div class="caption">{{ store.state.idn.version }}</div>
        </template>
        <div v-else class="caption">{{ t("Шукаю прилад…", "Looking for the meter…") }}</div>
        <div
          v-if="connected() && store.state?.system"
          class="caption row battery"
          :class="{ low: store.state.system.batteryPct <= 15 }"
        >
          <BatteryMedium :size="14" />
          {{ store.state.system.batteryPct }}%
          <Zap v-if="store.state.system.charging" :size="12" />
        </div>
        <Switch v-model="demo" :label="t('Демо-прилад', 'Demo meter')" class="demo" />
      </footer>
    </aside>
    <main>
      <header class="toolbar" data-tauri-drag-region>
        <h1 data-tauri-drag-region>{{ sectionTitle(store.section) }}</h1>
        <div class="spacer" data-tauri-drag-region />
        <Badge />
        <label class="lang" :title="t('Мова', 'Language')">
          <Globe :size="14" />
          <select :value="lang" @change="setLang(($event.target as HTMLSelectElement).value)">
            <option v-for="l in languages" :key="l.code" :value="l.code">{{ l.name }}</option>
          </select>
        </label>
      </header>
      <div class="content">
        <Transition name="fade" mode="out-in">
          <KeepAlive>
            <component :is="views[store.section]" :key="store.section" />
          </KeepAlive>
        </Transition>
      </div>
    </main>
    <Toasts />
  </div>
</template>

<style scoped>
.window {
  display: flex;
  height: 100%;
}
.sidebar {
  width: 196px;
  flex: none;
  background: var(--sidebar);
  display: flex;
  flex-direction: column;
  padding: 12px 10px 12px;
  border-right: 1px solid rgba(0, 0, 0, 0.6);
}
.mac .sidebar {
  padding-top: 52px; /* under the traffic lights */
}
nav {
  display: flex;
  flex-direction: column;
  gap: 2px;
}
.item {
  appearance: none;
  border: 0;
  background: transparent;
  display: flex;
  align-items: center;
  gap: 10px;
  padding: 6px 10px;
  border-radius: 6px;
  color: #d9d9d9;
  font-size: 13px;
  text-align: left;
  cursor: pointer;
  transition: background 0.15s var(--ease), color 0.15s;
}
.item:hover:not(.on) {
  background: rgba(255, 255, 255, 0.05);
}
.item.on {
  background: var(--sidebar-sel);
  color: #fff;
}
.item .icon {
  color: var(--text-2);
  transition: color 0.2s;
}
.item.on .icon {
  color: var(--c);
}
footer {
  border-top: 1px solid rgba(255, 255, 255, 0.08);
  padding: 10px 4px 0;
  display: flex;
  flex-direction: column;
  gap: 3px;
}
.model {
  font-weight: 650;
  font-size: 12px;
}
.battery {
  gap: 4px;
}
.battery.low {
  color: var(--red);
}
.demo {
  margin-top: 8px;
  font-size: 12px;
}
main {
  flex: 1;
  min-width: 0;
  display: flex;
  flex-direction: column;
}
.toolbar {
  height: 52px;
  flex: none;
  display: flex;
  align-items: center;
  gap: 10px;
  padding: 0 16px;
}
h1 {
  margin: 0;
  font-size: 15px;
  font-weight: 700;
}
.lang {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  color: var(--text-2);
}
.lang select {
  background-color: var(--control);
  border: 0;
  font-size: 12px;
  padding: 3px 24px 3px 8px;
}
.content {
  flex: 1;
  min-height: 0;
  overflow: auto;
  padding: 4px 16px 16px;
}
.content > * {
  min-height: 100%;
}
</style>
