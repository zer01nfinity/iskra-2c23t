<!-- Signal generator: waveform, frequency, amplitude, duty and the output,
     presets, the servo tester and the arbitrary-waveform upload. Changes go
     to the meter with "Apply"; the fields follow the meter's GEN? state. -->
<script setup lang="ts">
import { computed, onActivated, onDeactivated, onUnmounted, ref, watch } from "vue";
import { Power } from "lucide-vue-next";
import { api, errorText, type GenState } from "../api";
import { connected, flash, refreshDevice, store } from "../store";
import { t } from "../i18n";
import { hz } from "../units";
import Panel from "../components/Panel.vue";
import Chip from "../components/Chip.vue";
import Slider from "./generator/Slider.vue";
import ServoPanel from "./generator/ServoPanel.vue";
import ArbPanel from "./generator/ArbPanel.vue";

const WAVES = [
  "SINE", "SQUARE", "SAW", "HALF", "FULL", "STEPUP", "STEPDN", "EXPUP",
  "EXPDN", "DC", "MULTI", "SINK", "LORENTZ", "TRI", "NOISE", "ARB",
];
const PRESETS: [string, string, number, number, number][] = [
  ["1 kHz SINE 1 Vpp", "SINE", 1000, 1.0, 50],
  ["50 Hz SINE", "SINE", 50, 3.3, 50],
  ["10 kHz SQUARE", "SQUARE", 10_000, 3.3, 50],
  ["PWM 25 kHz 30 %", "SQUARE", 25_000, 3.3, 30],
  ["1 MHz SINE", "SINE", 1_000_000, 3.3, 50],
  ["NOISE", "NOISE", 1000, 3.3, 50],
];
const UNITS = [
  { v: 1, label: "Hz" },
  { v: 1e3, label: "kHz" },
  { v: 1e6, label: "MHz" },
];

const wave = ref("SINE");
const freq = ref("1");
const unit = ref(1e3);
const amp = ref(3.3);
const duty = ref(50);
const busy = ref(false);

const gen = computed(() => (connected() ? store.device.gen : null));
const dutyOn = computed(() => ["SQUARE", "TRI", "SINK", "ARB"].includes(wave.value));
const summary = computed(() => (gen.value ? `${gen.value.wave} · ${hz(gen.value.freqHz)} · ${gen.value.ampVolts.toFixed(1)} Vpp` : ""));

function setFreq(v: number) {
  unit.value = v >= 1e6 ? 1e6 : v >= 1e3 ? 1e3 : 1;
  freq.value = String(Number((v / unit.value).toPrecision(12)));
}

// load the fields from the meter whenever its state changes
let loaded = "";
function load(g: GenState | null) {
  const key = JSON.stringify(g);
  if (!g || key === loaded) return;
  loaded = key;
  wave.value = g.wave;
  setFreq(g.freqHz);
  amp.value = g.ampVolts;
  duty.value = g.dutyPercent;
}
watch(gen, load, { immediate: true });

async function apply() {
  const f = Number(freq.value.trim().replace(",", "."));
  if (!freq.value.trim() || !isFinite(f) || f <= 0) {
    flash(t("Частота — число", "Frequency must be a number"), true);
    return;
  }
  const v = f * unit.value;
  if (v < 1 || v > 2_000_000) {
    flash(t("Частота 1 Гц … 2 МГц", "Frequency 1 Hz … 2 MHz"), true);
    return;
  }
  busy.value = true;
  try {
    const r = await api.section("generator", { op: "apply", wave: wave.value, freq: v, amp: amp.value, duty: duty.value });
    if (r?.gen) store.device.gen = r.gen;
    flash(t("Застосовано", "Applied"));
  } catch (e) {
    flash(errorText(e), true);
  } finally {
    busy.value = false;
  }
}

async function output() {
  try {
    const r = await api.section("generator", { op: "output", on: !gen.value?.output });
    if (r?.gen) store.device.gen = r.gen;
  } catch (e) {
    flash(errorText(e), true);
  }
}

function preset(p: [string, string, number, number, number]) {
  wave.value = p[1];
  setFreq(p[2]);
  amp.value = p[3];
  duty.value = p[4];
  apply();
}

// ⌘↩ / Ctrl+Enter applies, like the Swift app
function keys(e: KeyboardEvent) {
  if ((e.metaKey || e.ctrlKey) && e.key === "Enter" && connected()) {
    e.preventDefault();
    apply();
  }
}
onActivated(() => {
  refreshDevice();
  window.addEventListener("keydown", keys);
});
const off = () => window.removeEventListener("keydown", keys);
onDeactivated(off);
onUnmounted(off);
</script>

<template>
  <div class="gen">
    <div class="left">
      <Panel :title="t('Форма', 'Waveform')" accent="var(--violet)">
        <template #trailing>
          <Transition name="fade" mode="out-in">
            <span :key="summary" class="caption tnum">{{ summary }}</span>
          </Transition>
        </template>
        <div class="waves">
          <Chip v-for="w in WAVES" :key="w" :title="w" :on="wave === w" accent="var(--violet)" @click="wave = w" />
        </div>
      </Panel>

      <Panel :title="t('Параметри', 'Settings')" accent="var(--violet)" :class="{ off: !connected() }">
        <div class="fields">
          <div class="field">
            <span class="caption">{{ t("Частота", "Frequency") }}</span>
            <div class="row">
              <input
                v-model="freq"
                type="text"
                class="freq digits"
                placeholder="1"
                :disabled="!connected()"
                @keydown.enter="apply"
              />
              <select v-model.number="unit" class="unit" :disabled="!connected()">
                <option v-for="u in UNITS" :key="u.v" :value="u.v">{{ u.label }}</option>
              </select>
            </div>
          </div>
          <div class="field grow">
            <span class="caption">{{ t("Амплітуда, Vpp", "Amplitude, Vpp") }}</span>
            <div class="row">
              <Slider v-model="amp" :min="0.1" :max="3.3" :step="0.1" :ticks="32" :disabled="!connected()" />
              <span class="val digits">{{ amp.toFixed(1) }}</span>
            </div>
          </div>
          <div class="field grow" :class="{ dim: !dutyOn }">
            <span class="caption">{{ t("Заповнення, %", "Duty, %") }}</span>
            <div class="row">
              <Slider v-model="duty" :min="1" :max="100" :step="1" :ticks="49" :disabled="!connected() || !dutyOn" />
              <span class="val digits">{{ Math.round(duty) }}</span>
            </div>
          </div>
        </div>
        <div class="row">
          <button class="btn primary" :disabled="!connected() || busy" @click="apply">{{ t("Застосувати", "Apply") }}</button>
          <button class="btn out" :class="{ on: gen?.output }" :disabled="!connected()" @click="output">
            <Power :size="13" :stroke-width="2.4" class="pw" />
            {{ gen?.output ? t("Вихід увімк.", "Output on") : t("Вихід вимк.", "Output off") }}
          </button>
        </div>
        <div class="divider" />
        <div class="row presets">
          <button v-for="p in PRESETS" :key="p[0]" class="btn small" :disabled="!connected()" @click="preset(p)">{{ p[0] }}</button>
        </div>
      </Panel>

      <ArbPanel />
    </div>

    <div class="right">
      <ServoPanel />
      <Panel :title="t('Підказка', 'Hint')">
        <div class="hint">
          {{
            t(
              "Зміни застосовуються кнопкою «Застосувати». Вихід генератора — роз’єм GEN на приладі; амплітуда від піку до піку до 3.3 В. Під час розгортки Bode генератор зайнятий.",
              "Changes apply with “Apply”. The output is the GEN socket; amplitude peak to peak up to 3.3 V. The generator is busy during a Bode sweep.",
            )
          }}
        </div>
      </Panel>
    </div>
  </div>
</template>

<style scoped>
.gen {
  display: flex;
  gap: 14px;
  align-items: flex-start;
  --accent: var(--violet);
}
.left {
  flex: 1;
  min-width: 0;
  display: flex;
  flex-direction: column;
  gap: 14px;
}
.right {
  width: 330px;
  flex: none;
  display: flex;
  flex-direction: column;
  gap: 14px;
}
.waves {
  display: grid;
  grid-template-columns: repeat(8, 1fr);
  gap: 6px;
}
.waves :deep(.t) {
  font-size: 12.5px;
}
.fields {
  display: flex;
  align-items: flex-end;
  gap: 18px;
}
.field {
  display: flex;
  flex-direction: column;
  gap: 4px;
  transition: opacity 0.2s;
}
.field.grow {
  flex: 1;
  min-width: 0;
}
.field.dim .val {
  opacity: 0.4;
}
.freq {
  width: 140px;
  font-size: 22px;
  padding: 1px 8px;
  height: 32px;
}
.unit {
  width: 80px;
  height: 26px;
}
.val {
  font-size: 20px;
  width: 46px;
  text-align: right;
  flex: none;
  transition: opacity 0.2s;
}
.btn.out .pw {
  transition: color 0.2s, filter 0.2s;
}
.btn.out.on .pw {
  color: var(--green);
  filter: drop-shadow(0 0 4px var(--green));
}
.divider {
  height: 1px;
  background: rgba(255, 255, 255, 0.08);
}
.presets {
  flex-wrap: wrap;
  gap: 6px;
}
.hint {
  font-size: 13px;
  color: var(--text-2);
  line-height: 1.4;
}
.tnum {
  font-variant-numeric: tabular-nums;
}
.off .caption {
  opacity: 0.6;
}
</style>
