<!-- The local HTTP API (127.0.0.1 only): port, "allow control", and when it
     runs the URL, the token (with copy) and the endpoints. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import { Copy, Check } from "lucide-vue-next";
import { flash, store } from "../../store";
import { t } from "../../i18n";
import Panel from "../../components/Panel.vue";
import Switch from "../../components/Switch.vue";
import { saveSettings, sys, toggleServer } from "./backend";

const info = computed(() => sys.status?.api ?? null);
const running = computed({
  get: () => !!info.value,
  set: (on: boolean) => toggleServer("api", on),
});
const copied = ref(false);

function port(e: Event) {
  const v = Math.round(Number((e.target as HTMLInputElement).value));
  if (v >= 1 && v <= 65535) saveSettings({ api_port: v });
}

async function copy() {
  if (!info.value) return;
  try {
    await navigator.clipboard.writeText(info.value.token);
    copied.value = true;
    setTimeout(() => (copied.value = false), 1400);
    flash(t("Скопійовано", "Copied"));
  } catch {
    /* no clipboard */
  }
}
</script>

<template>
  <Panel :title="t('Локальний HTTP API', 'Local HTTP API')">
    <template #trailing>
      <span v-if="sys.busy.api" class="spinner" />
      <Switch v-model="running" :disabled="sys.busy.api" />
    </template>
    <div class="row" :class="{ locked: running }">
      <span class="weak">{{ t("Порт", "Port") }}</span>
      <input type="number" min="1" max="65535" class="port" :value="store.settings.api_port ?? 8765" :disabled="running" @change="port" />
      <label class="check">
        <input
          type="checkbox"
          :checked="store.settings.api_allow_control"
          :disabled="running"
          @change="saveSettings({ api_allow_control: ($event.target as HTMLInputElement).checked })"
        />
        {{ t("дозволити керування", "allow control") }}
      </label>
    </div>
    <Transition name="grow">
      <div v-if="info" class="info">
        <div class="kv">
          <span class="weak">URL</span>
          <span class="sel">{{ info.url }}</span>
          <span class="weak">{{ t("Токен", "Token") }}</span>
          <span class="token">
            <span class="mono sel">{{ info.token }}</span>
            <button class="icon" :title="t('Копіювати', 'Copy')" @click="copy">
              <Transition name="swap" mode="out-in">
                <Check v-if="copied" key="c" :size="12" class="ok" />
                <Copy v-else key="p" :size="12" />
              </Transition>
            </button>
          </span>
        </div>
        <div class="endpoints mono">
          <span>/api/state</span><span>/api/reading</span><span>/api/events (SSE)</span><span>/metrics (Prometheus)</span>
          <span v-if="store.settings.api_allow_control">POST /api/command</span>
        </div>
      </div>
    </Transition>
    <div class="note">
      {{ t("Лише 127.0.0.1: Grafana, Home Assistant, скрипти на цьому Mac.", "127.0.0.1 only: Grafana, Home Assistant, scripts on this Mac.") }}
    </div>
  </Panel>
</template>

<style scoped src="./servers.css"></style>
