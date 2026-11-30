<!-- The meter's own data logger (firmware u8): LOG_nn.CSV on its drive. The
     state is polled every 2 s while the section is open. -->
<script setup lang="ts">
import { computed, onActivated, onDeactivated, onMounted, onUnmounted, ref, watch } from "vue";
import { connected, store } from "../../store";
import { fill, t } from "../../i18n";
import { api, type LogState } from "../../api";
import Panel from "../../components/Panel.vue";
import Stepper from "./Stepper.vue";
import { system } from "./backend";

const log = ref<LogState | null>(null);
const interval = ref(1);
const can = computed(() => connected() && !!store.state?.caps.u8);

async function poll() {
  if (!can.value) return;
  try {
    log.value = (await api.section("system", { op: "log", action: "status" })).log;
  } catch {
    /* the meter is busy or gone: try again next time */
  }
}
let timer = 0;
const startPoll = () => {
  clearInterval(timer);
  poll();
  timer = window.setInterval(poll, 2000);
};
onMounted(startPoll);
onActivated(startPoll);
onDeactivated(() => clearInterval(timer));
onUnmounted(() => clearInterval(timer));
watch(can, poll);

async function toggle() {
  const r = await system(log.value?.active ? { op: "log", action: "stop" } : { op: "log", action: "start", interval: interval.value });
  if (r) log.value = r.log;
}
</script>

<template>
  <Panel :title="t('Журнал на приладі', 'Logger on the meter')" :class="{ off: !store.state?.caps.u8 }">
    <div class="caption">
      {{ t("Прилад сам пише показання мультиметра у LOG_nn.CSV на свій диск (384 виміри на файл).",
           "The meter writes the multimeter readings to LOG_nn.CSV on its drive (384 samples per file).") }}
    </div>
    <div class="row">
      <span class="interval">{{ t("Інтервал: ", "Interval: ") + `${interval} s` }}</span>
      <Stepper v-model="interval" :min="1" :max="3600" :disabled="!store.state?.caps.u8" />
      <div class="spacer" />
      <button class="btn" :class="{ rec: log?.active }" :disabled="!can" @click="toggle">
        <span v-if="log?.active" class="dot" />
        {{ log?.active ? t("Стоп і зберегти", "Stop and save") : t("Почати", "Start") }}
      </button>
    </div>
    <Transition name="fade-line">
      <div v-if="log" class="state mono">
        {{ log.active
          ? fill(t("пише: %d вим., кожні %d с", "recording: %d samples every %d s"), log.samples, log.intervalS)
          : fill(t("вимкнено · файлів: %d", "off · files: %d"), log.files) }}
      </div>
    </Transition>
  </Panel>
</template>

<style scoped>
.off {
  opacity: 0.55;
}
.interval {
  font-size: 13px;
  font-variant-numeric: tabular-nums;
}
.state {
  font-size: 11.5px;
  font-family: var(--font);
  font-weight: 550;
}
.btn.rec {
  background: var(--red);
  color: #fff;
}
.dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: #fff;
  animation: rec 1.4s ease-in-out infinite;
}
@keyframes rec {
  50% {
    opacity: 0.3;
  }
}
.fade-line-enter-active {
  transition: opacity 0.25s var(--ease);
}
.fade-line-enter-from {
  opacity: 0;
}
</style>
