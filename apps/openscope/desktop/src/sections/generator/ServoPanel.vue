<!-- Servo tester on the generator's square wave: a pulse of 0.5–2.5 ms, the
     frame rate chosen by the backend (servo::settings), a back-and-forth
     sweep (1–2 ms over 4 s, a new pulse every 200 ms). -->
<script setup lang="ts">
import { onDeactivated, onUnmounted, ref, watch } from "vue";
import { api, errorText } from "../../api";
import { connected, flash, store } from "../../store";
import { t } from "../../i18n";
import Panel from "../../components/Panel.vue";
import Switch from "../../components/Switch.vue";
import Slider from "./Slider.vue";

const MIN = 0.5;
const MAX = 2.5;
const CENTER = 1.5;

interface ServoSettings { freqHz: number; duty: number; pulseMs: number; errorUs: number }
const pulse = ref(CENTER);
const on = ref(false);
const sweeping = ref(false);
const info = ref<ServoSettings | null>(null);

async function servo(apply: boolean): Promise<boolean> {
  try {
    const r = await api.section("generator", { op: "servo", pulse: pulse.value, apply });
    if (r) info.value = r;
    return true;
  } catch (e) {
    flash(errorText(e), true);
    return false;
  }
}

/** Sends the pulse to the meter while the tester is on (else only the info). */
const apply = () => servo(on.value && connected());

let infoBusy = false;
watch(pulse, async () => {
  if (infoBusy) return;
  infoBusy = true;
  // until the info matches the pulse the slider ended on
  let asked = NaN;
  while (asked !== pulse.value) {
    asked = pulse.value;
    await servo(false);
  }
  infoBusy = false;
}, { immediate: true });

function set(ms: number) {
  pulse.value = ms;
  apply();
}

watch(on, async (v) => {
  if (v && !(await servo(true))) return;
  try {
    const r = await api.section("generator", { op: "output", on: v });
    if (r?.gen) store.device.gen = r.gen;
  } catch (e) {
    flash(errorText(e), true);
  }
});

// the sweep: 1..2 ms and back over 4 s
let timer = 0;
let t0 = 0;
function tick() {
  const phase = (((Date.now() - t0) / 1000) % 4) / 4;
  const tri = phase < 0.5 ? phase * 2 : 2 - phase * 2;
  pulse.value = 1 + tri;
  apply().finally(() => {
    if (sweeping.value) timer = window.setTimeout(tick, 200);
  });
}
watch(sweeping, (v) => {
  clearTimeout(timer);
  if (v) {
    t0 = Date.now();
    tick();
  }
});
const stop = () => {
  sweeping.value = false;
  clearTimeout(timer);
};
onDeactivated(stop);
onUnmounted(stop);
</script>

<template>
  <Panel :title="t('Тестер серво', 'Servo tester')" accent="var(--violet)" :class="{ off: !connected() }">
    <template #trailing><Switch v-model="on" :disabled="!connected()" /></template>
    <div class="row">
      <Slider v-model="pulse" :min="MIN" :max="MAX" :step="0.01" :disabled="!connected()" @change="apply" />
      <span class="ms digits">{{ pulse.toFixed(2) }} ms</span>
    </div>
    <div class="row btns">
      <button class="btn small" :disabled="!connected()" @click="set(1.0)">1.0 ms</button>
      <button class="btn small" :disabled="!connected()" @click="set(CENTER)">{{ t("центр", "center") }}</button>
      <button class="btn small" :disabled="!connected()" @click="set(2.0)">2.0 ms</button>
      <button class="btn small toggle" :class="{ on: sweeping }" :disabled="!connected()" @click="sweeping = !sweeping">
        {{ t("качання", "sweep") }}
      </button>
    </div>
    <div v-if="info" class="caption info">
      {{ info.freqHz }} Hz · {{ info.duty }} % · {{ (info.pulseMs * 1000).toFixed(0) }} µs (±{{ info.errorUs.toFixed(0) }} µs)
    </div>
    <div class="note">
      {{
        t(
          "Імпульс 0.5–2.5 мс; частота кадрів 40–60 Гц підбирається так, щоб імпульс був точним при цілому заповненні. Сигнал серво — з GEN, мінус — спільний.",
          "Pulse 0.5–2.5 ms; the frame rate (40–60 Hz) is chosen so the pulse is exact with a whole-percent duty. Servo signal from GEN, common ground.",
        )
      }}
    </div>
  </Panel>
</template>

<style scoped>
.ms {
  font-size: 16px;
  width: 84px;
  text-align: right;
  flex: none;
}
.btns {
  gap: 6px;
}
.toggle {
  transition: background 0.2s var(--ease), color 0.2s;
}
.toggle.on,
.toggle.on:hover:not(:disabled) {
  background: var(--violet);
  color: #000;
}
.info {
  font-variant-numeric: tabular-nums;
}
.note {
  font-size: 11px;
  color: var(--text-2);
  line-height: 1.35;
}
</style>
