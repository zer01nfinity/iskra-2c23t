<!-- The tray widget (like PrintFarm): connection, battery, the reading and
     quick controls — screen, meter mode and flags, generator, scope RUN/STOP,
     the meter's own data logger. -->
<script setup lang="ts">
import { computed, ref, watch } from "vue";
import { Activity } from "lucide-vue-next";
import { api } from "./api";
import { connected, flash, refreshDevice, run, runRefresh, store } from "./store";
import { t } from "./i18n";
import { hz } from "./units";
import Badge from "./components/Badge.vue";
import Chip from "./components/Chip.vue";
import Segmented from "./components/Segmented.vue";
import RollingNumber from "./components/RollingNumber.vue";
import Toasts from "./components/Toasts.vue";

const r = computed(() => (connected() ? store.reading : null));
const d = computed(() => r.value?.display);
const f = computed(() => r.value?.reading.flags ?? { hold: false, rel: false, lock: false, hazard: 0 });
const gen = computed(() => store.device.gen);
const log = computed(() => store.device.log);
const freq = ref("");

const modes = [
  ["DCV", "V⎓"], ["ACV", "V~"], ["RES", "Ω"], ["DIODE", "▶|"],
  ["CAP", "⊣⊢"], ["TEMP", "°C"], ["DCMA", "mA"], ["AUTO", "AUTO"],
];
const screen = computed({
  get: () => store.state?.screen ?? "",
  set: (s: string) => run(`SCREEN ${s}`),
});
const toneColor = computed(
  () => ({ danger: "var(--red)", warn: "var(--yellow)", held: "var(--text-2)", ok: "var(--green)", "": "var(--text)" })[d.value?.tone ?? ""],
);

// the widget is shown and hidden; reload the generator state each time
document.addEventListener("visibilitychange", () => document.visibilityState === "visible" && refreshDevice());
watch(() => store.state?.screen, refreshDevice);

function applyFreq() {
  const v = freq.value.trim();
  if (!v) return;
  if (!/^\d{1,7}(\.\d{1,3})?[kKM]?$/.test(v)) {
    flash(t("частота: 1…2000000, можна 1k, 2.5M", "frequency: 1…2000000, 1k, 2.5M allowed"), true);
    return;
  }
  runRefresh(`GEN:FREQ ${v}`);
}
async function toggleLog() {
  await run(log.value?.active ? "LOG:STOP" : "LOG:START 1");
  refreshDevice();
}
</script>

<template>
  <div class="widget">
    <header class="row">
      <Activity :size="15" class="logo" />
      <b>OpenScope</b>
      <div class="spacer" />
      <Badge />
    </header>
    <div v-if="store.state?.idn" class="caption ellipsis">
      {{ store.state.idn.model }} {{ store.state.idn.hw }} · {{ store.state.idn.version }}
      <template v-if="store.state.system"> · {{ store.state.system.batteryPct }}%{{ store.state.system.charging ? " ⚡" : "" }}</template>
    </div>

    <div class="reading">
      <div class="row">
        <span class="mtitle">{{ d?.title ?? "—" }}</span>
        <div class="spacer" />
        <span class="flags">{{ [f.hold && "HOLD", f.rel && "REL", f.lock && "LOCK"].filter(Boolean).join(" ") }}</span>
      </div>
      <div class="value">
        <RollingNumber :text="d?.text ?? '----'" class="num" :style="{ color: toneColor }" />
        <span class="unit">{{ d?.unit }}</span>
      </div>
      <div v-if="r && !r.reading.dmm" class="caption cyan">{{ t("на приладі інший екран", "another screen on the meter") }}</div>
    </div>

    <template v-if="connected()">
      <hr />
      <Segmented
        v-model="screen"
        :options="[
          { value: 'DMM', label: t('Мультиметр', 'Meter') },
          { value: 'SCOPE', label: t('Осцилограф', 'Scope') },
          { value: 'GEN', label: t('Генератор', 'Generator') },
        ]"
      />
      <template v-if="store.state?.screen === 'DMM'">
        <div class="grid4">
          <Chip v-for="[m, s] in modes" :key="m" :title="s" :on="r?.reading.mode === m" @click="run(`MEAS:MODE ${m}`)" />
        </div>
        <div class="grid4">
          <Chip title="HOLD" :on="f.hold" accent="var(--cyan)" @click="run(`MEAS:HOLD ${f.hold ? 'OFF' : 'ON'}`)" />
          <Chip title="REL" :on="f.rel" accent="var(--cyan)" @click="run(`MEAS:REL ${f.rel ? 'OFF' : 'ON'}`)" />
          <Chip :title="t('ДІАПАЗОН', 'RANGE')" :on="f.lock" accent="var(--cyan)" @click="run(`MEAS:LOCK ${f.lock ? 'OFF' : 'ON'}`)" />
          <Chip :title="t('СКИНУТИ', 'RESET')" accent="var(--cyan)" @click="run('MEAS:STAT:RESET')" />
        </div>
      </template>
      <div class="caption">
        {{ t("Генератор", "Generator") }}
        <template v-if="gen"> &nbsp;{{ gen.wave }} · {{ hz(gen.freqHz) }} · {{ gen.ampVolts.toFixed(1) }} V</template>
      </div>
      <div class="row">
        <Chip :title="t('ВИХІД', 'OUTPUT')" :on="!!gen?.output" accent="var(--violet)" class="out"
          @click="runRefresh(`GEN:OUT ${gen?.output ? 'OFF' : 'ON'}`)" />
        <select :value="gen?.wave ?? 'SINE'" @change="runRefresh(`GEN:WAVE ${($event.target as HTMLSelectElement).value}`)">
          <option v-for="w in ['SINE', 'SQUARE', 'TRI', 'SAW', 'NOISE', 'DC']" :key="w">{{ w }}</option>
        </select>
        <input v-model="freq" type="text" placeholder="1k" class="grow" @keydown.enter="applyFreq" />
        <button class="btn" @click="applyFreq">OK</button>
      </div>
      <div class="row quick">
        <Chip
          v-if="store.state?.screen === 'SCOPE'"
          :title="store.device.scopeRunning ? '▶ RUN' : '■ STOP'"
          :on="!!store.device.scopeRunning"
          accent="var(--cyan)"
          @click="runRefresh(store.device.scopeRunning ? 'SCOPE:STOP' : 'SCOPE:RUN')"
        />
        <Chip
          v-if="store.state?.caps.u8"
          :title="log?.active ? `● REC ${log.samples}` : t('ЗАПИС', 'LOG')"
          :on="!!log?.active"
          accent="var(--red)"
          @click="toggleLog"
        />
      </div>
    </template>
    <p v-else class="caption">
      {{ t("Увімкніть прилад і під’єднайте USB — програма знайде його сама.", "Switch the meter on and plug it in — the app finds it by itself.") }}
    </p>
    <hr />
    <footer class="row">
      <button class="amber-link" @click="api.showMain()">{{ t("Відкрити OpenScope", "Open OpenScope") }}</button>
      <div class="spacer" />
      <button class="amber-link" @click="api.quit()">{{ t("Вийти", "Quit") }}</button>
    </footer>
    <Toasts />
  </div>
</template>

<style scoped>
.widget {
  margin: 1px;
  max-width: 338px;
  background: rgba(36, 36, 36, 0.97);
  border: 1px solid rgba(255, 255, 255, 0.1);
  border-radius: 12px;
  padding: 14px;
  display: flex;
  flex-direction: column;
  gap: 9px;
  overflow: hidden;
}
.logo {
  color: var(--amber);
}
.ellipsis {
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.reading {
  position: relative;
  background: #1b1b1b;
  border-radius: 10px;
  padding: 8px 12px 8px 16px;
}
.reading::before {
  content: "";
  position: absolute;
  left: 0;
  top: 8px;
  bottom: 8px;
  width: 3px;
  border-radius: 2px;
  background: var(--amber);
}
.mtitle {
  font-size: 11px;
  font-weight: 700;
  color: var(--amber);
}
.flags {
  font-size: 10.5px;
  font-weight: 700;
  color: var(--cyan);
}
.value {
  display: flex;
  justify-content: flex-end;
  align-items: baseline;
  gap: 6px;
}
.num {
  font-size: 38px;
}
.unit {
  font-size: 17px;
  font-weight: 700;
  color: var(--amber);
}
.cyan {
  color: var(--cyan);
}
hr {
  border: 0;
  border-top: 1px solid rgba(255, 255, 255, 0.08);
  margin: 2px 0;
  width: 100%;
}
.grid4 {
  display: grid;
  grid-template-columns: repeat(4, 1fr);
  gap: 5px;
}
.out {
  width: 80px;
}
.grow {
  flex: 1;
  min-width: 0;
}
.quick > * {
  flex: 1;
}
.amber-link {
  appearance: none;
  border: 0;
  background: none;
  color: var(--amber);
  padding: 0;
  cursor: pointer;
  font-size: 13px;
}
.amber-link:hover {
  text-decoration: underline;
}
</style>
