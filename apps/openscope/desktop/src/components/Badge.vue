<!-- Connection pill: green when the meter answers, cyan for the demo meter. -->
<script setup lang="ts">
import { computed } from "vue";
import { store } from "../store";
import { t } from "../i18n";

const s = computed(() => store.state);
const color = computed(() => {
  if (s.value?.state === "on") return s.value.demo ? "var(--cyan)" : "var(--green)";
  if (s.value?.state === "connecting") return "var(--yellow)";
  return "var(--text-3)";
});
const text = computed(() => {
  if (s.value?.state === "on") return s.value.demo ? t("Демо-прилад", "Demo meter") : t("Прилад підключено", "Meter connected");
  if (s.value?.state === "connecting") return t("Підключення…", "Connecting…");
  return t("Прилад не підключено", "No meter");
});
</script>

<template>
  <div class="badge" :style="{ '--c': color }">
    <span class="dot" :class="{ live: s?.state === 'on' }" />
    <span>{{ text }}</span>
  </div>
</template>

<style scoped>
.badge {
  display: inline-flex;
  align-items: center;
  gap: 7px;
  padding: 3px 10px;
  border-radius: 999px;
  font-size: 12px;
  font-weight: 550;
  background: color-mix(in srgb, var(--c) 16%, transparent);
  transition: background 0.3s;
}
.dot {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  background: var(--c);
  transition: background 0.3s;
}
.dot.live {
  box-shadow: 0 0 6px var(--c);
  animation: pulse 2.4s ease-in-out infinite;
}
@keyframes pulse {
  50% {
    box-shadow: 0 0 1px var(--c);
  }
}
</style>
