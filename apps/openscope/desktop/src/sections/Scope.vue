<!-- Oscilloscope: live capture (WAVE?), signal / spectrum / Bode / XY & V-I /
     power / bus decoder views, measurements, pass-fail mask, reference
     waveforms and exports (CSV, LTspice PWL). The analysis runs in the
     backend (sections/scope.rs); this side draws and asks. -->
<script setup lang="ts">
import { computed, onActivated, onDeactivated, onMounted, onUnmounted, watch } from "vue";
import { Play, Square } from "lucide-vue-next";
import { errorText } from "../api";
import { connected, flash, store } from "../store";
import { t } from "../i18n";
import { si } from "../units";
import Panel from "../components/Panel.vue";
import Segmented from "../components/Segmented.vue";
import Plot from "./scope/Plot.vue";
import Panels from "./scope/Panels.vue";
import { capture, demoSignalFor, loadBode, reanalyse, sc, status, type Mode } from "./scope/state";

const modes = computed<{ value: Mode; label: string }[]>(() => [
  { value: "signal", label: t("Сигнал", "Signal") },
  { value: "spectrum", label: t("Спектр", "Spectrum") },
  { value: "bode", label: "Bode" },
  { value: "xy", label: "XY / V-I" },
  { value: "power", label: t("Потужність", "Power") },
  { value: "decoder", label: t("Декодер", "Decoder") },
]);

const onScope = computed(() => connected() && store.state?.screen === "SCOPE");

// ---- live loop: one WAVE? at a time, 150 ms apart, only while visible
let visible = false;
let loopId = 0;
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

async function liveLoop() {
  const id = ++loopId;
  let misses = 0;
  while (id === loopId && visible && sc.live && connected()) {
    try {
      await capture(true);
      misses = 0;
    } catch (e) {
      misses++; // no frame yet after a settings change
      if (misses > 12) {
        sc.live = false;
        flash(errorText(e), true);
      }
    }
    await sleep(150);
  }
}
function restartLoop() {
  loopId++;
  if (visible && sc.live && connected()) liveLoop();
}
watch(() => [sc.live, connected()], restartLoop);

async function captureOnce() {
  try {
    await capture();
  } catch {
    /* shown */
  }
}

async function toggleRun() {
  await status({ op: "run", on: sc.running === false });
}

// ---- the demo meter feeds whatever the view needs
let demoSent = "";
function syncDemo() {
  if (!(store.state?.demo && connected())) {
    demoSent = "";
    return;
  }
  const want = demoSignalFor();
  if (want !== demoSent) {
    demoSent = want;
    status({ op: "demoSignal", signal: want });
  }
}

// ---- options: re-analyse the last capture (debounced)
let optTimer = 0;
function options() {
  clearTimeout(optTimer);
  optTimer = window.setTimeout(() => {
    if (sc.capture) reanalyse();
  }, 60);
}

watch(() => sc.mode, (m) => {
  if (m === "bode") loadBode();
  syncDemo();
  options();
});
watch(() => sc.bus, syncDemo);
watch(() => [connected(), store.state?.demo], syncDemo);
watch(() => [connected(), store.state?.screen], () => visible && status());

function keys(e: KeyboardEvent) {
  if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === "r" && visible && connected()) {
    e.preventDefault();
    captureOnce();
  }
}

onMounted(() => window.addEventListener("keydown", keys));
onUnmounted(() => {
  window.removeEventListener("keydown", keys);
  visible = false;
  loopId++;
});
onActivated(() => {
  visible = true;
  status();
  syncDemo();
  restartLoop();
});
onDeactivated(() => {
  visible = false;
  loopId++;
});

const sampleInfo = computed(() => (sc.capture ? `${sc.capture.n} × ${si(sc.capture.sampleNs * 1e-9, "s")}` : ""));
</script>

<template>
  <div class="scope">
    <div class="left">
      <Panel class="tools" :class="{ off: !connected() }">
        <Segmented v-model="sc.mode" :options="modes" />
        <div class="row">
          <label class="ch c1"><input v-model="sc.show[0]" type="checkbox" />CH1</label>
          <label class="ch c2"><input v-model="sc.show[1]" type="checkbox" />CH2</label>
          <Transition name="fade">
            <span v-if="sampleInfo" class="caption mono">{{ sampleInfo }}</span>
          </Transition>
          <div class="spacer" />
          <button class="btn" :disabled="!onScope || !connected()" @click="toggleRun">
            <Play v-if="sc.running === false" :size="11" fill="currentColor" />
            <Square v-else :size="10" fill="currentColor" />
            {{ sc.running === false ? "RUN" : "STOP" }}
          </button>
          <button class="btn live" :class="{ on: sc.live }" :disabled="!connected()" @click="sc.live = !sc.live">
            <span class="dot" />{{ t("Наживо", "Live") }}
          </button>
          <button class="btn" :disabled="!connected()" title="⌘R" @click="captureOnce">{{ t("Захопити", "Capture") }}</button>
        </div>
      </Panel>
      <Plot />
      <Transition name="pop">
        <Panel v-if="sc.mode === 'decoder' && sc.decoder?.count" :title="t('Кадри', 'Frames')" class="frames">
          <div class="mono text">{{ sc.decoder.text }}</div>
        </Panel>
      </Transition>
    </div>
    <div class="right">
      <Panels @options="options" />
    </div>
  </div>
</template>

<style scoped>
.scope {
  display: flex;
  gap: 14px;
  height: 100%;
}
.left {
  flex: 1;
  min-width: 0;
  display: flex;
  flex-direction: column;
  gap: 10px;
}
.right {
  width: 330px;
  flex: none;
  overflow-y: auto;
  overflow-x: hidden;
  margin-right: -6px;
  padding-right: 6px;
}
.tools {
  padding: 12px 14px;
  gap: 9px;
}
.tools.off {
  opacity: 0.7;
}
.ch {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  font-size: 13px;
  font-weight: 550;
  cursor: pointer;
}
.c1 {
  color: var(--ch1);
}
.c2 {
  color: var(--ch2);
}
.c1 input {
  accent-color: var(--ch1);
}
.c2 input {
  accent-color: var(--ch2);
}
.live .dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: var(--text-3);
  transition: background 0.2s, box-shadow 0.2s;
}
.live.on {
  background: var(--green);
  color: #000;
}
.live.on:hover:not(:disabled) {
  background: var(--green);
  filter: brightness(1.08);
}
.live.on .dot {
  background: #063;
  animation: blink 1.2s ease-in-out infinite;
}
@keyframes blink {
  50% {
    opacity: 0.3;
  }
}
.frames {
  flex: none;
}
.text {
  font-size: 13px;
  white-space: pre-wrap;
  word-break: break-all;
  user-select: text;
  -webkit-user-select: text;
}
</style>
