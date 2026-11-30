<!-- Tests: a short script runs against the meter and checks readings
     (incoming inspection of a board: supply rails, resistors, signal path).
     The run lives in the backend; steps arrive as "test-step" events. -->
<script setup lang="ts">
import { computed, onActivated, onBeforeUnmount, onDeactivated, onMounted, ref, watch } from "vue";
import { Play, Square, FileDown } from "lucide-vue-next";
import { api, errorText, on } from "../api";
import { connected, flash } from "../store";
import { t } from "../i18n";
import Panel from "../components/Panel.vue";
import ScriptEditor from "./tests/ScriptEditor.vue";
import ResultsTable from "./tests/ResultsTable.vue";
import type { StepResult, Summary, TestsStatus } from "./tests/types";

const SYNTAX = `mode DCV | ACV | RES | …
screen DMM | SCOPE | GEN
wait 500ms | 2s
expect 4.9..5.1 V
expect 10k ±1% Ω within 3s
expect OPEN
gen wave SINE | freq 1k
gen amp 2.5 | duty 50 | out on
key F1 [long]
send <command>
note "text"
# comment`;

const script = ref("");
const errors = ref<{ line: number; msg: string }[]>([]);
const results = ref<StepResult[]>([]);
const summary = ref<Summary | null>(null);
const running = ref(false);
let runId = 0;
const isMac = navigator.userAgent.includes("Mac");
const shortcut = isMac ? "⌘⇧R" : "Ctrl+Shift+R";

const tests = (req: Record<string, unknown>) => api.section("tests", req);

/** A status reply; events of the same run may already have brought more steps. */
function apply(s: TestsStatus) {
  if (s.runId < runId) return;
  const same = s.runId === runId;
  runId = s.runId;
  if (!same || s.results.length >= results.value.length) results.value = s.results;
  if (!same || !summary.value) summary.value = s.summary;
  running.value = s.running && !summary.value;
}

onMounted(async () => {
  try {
    const s = await tests({ op: "status" });
    script.value = s.script;
    apply(s);
  } catch (e) {
    flash(errorText(e), true);
  }
});

on<{ runId: number; index: number; step: StepResult }>("test-step", (p) => {
  if (p.runId < runId) return;
  if (p.runId > runId) {
    // a step of a new run can arrive before the reply to "run"
    runId = p.runId;
    results.value = [];
    summary.value = null;
    running.value = true;
  }
  results.value.splice(p.index, 1, p.step);
});
on<{ runId: number; passed: number; failed: number; aborted: boolean; results?: StepResult[] }>("test-done", (p) => {
  if (p.runId < runId) return;
  runId = p.runId;
  if (p.results) results.value = p.results;
  summary.value = { passed: p.passed, failed: p.failed, aborted: p.aborted };
  running.value = false;
});

// parse while typing, save a moment after
let parseTimer = 0;
let saveTimer = 0;
watch(script, (text, old) => {
  clearTimeout(parseTimer);
  parseTimer = window.setTimeout(async () => {
    try {
      errors.value = (await tests({ op: "parse", script: text })).errors;
    } catch {
      /* keep the last errors */
    }
  }, old ? 120 : 0);
  if (old) {
    clearTimeout(saveTimer);
    saveTimer = window.setTimeout(save, 800);
  }
});
function save() {
  clearTimeout(saveTimer);
  tests({ op: "save", script: script.value }).catch(() => {});
}

const canRun = computed(() => connected() && errors.value.length === 0 && script.value.trim() !== "");

async function run() {
  if (!canRun.value || running.value) return;
  clearTimeout(saveTimer);
  try {
    apply(await tests({ op: "run", script: script.value }));
  } catch (e) {
    flash(errorText(e), true);
  }
}

async function stop() {
  try {
    apply(await tests({ op: "stop" }));
  } catch (e) {
    flash(errorText(e), true);
  }
}

async function report() {
  try {
    const r = await tests({ op: "report" });
    const name = await api.saveText(r.name, r.csv, "csv");
    if (name) flash(t("Збережено: ", "Saved: ") + name);
  } catch (e) {
    flash(errorText(e), true);
  }
}

/** The script line the run is on: the next step after the last result. */
const current = computed(() => {
  if (!running.value) return null;
  const last = results.value.length ? results.value[results.value.length - 1].line : 0;
  const lines = script.value.split("\n");
  for (let i = last; i < lines.length; i++) {
    const s = lines[i].replace(/#.*$/, "").trim();
    if (s) return i + 1;
  }
  return null;
});

// ⌘⇧R / Ctrl+Shift+R while the section is open
function keys(e: KeyboardEvent) {
  if ((e.metaKey || e.ctrlKey) && e.shiftKey && e.key.toLowerCase() === "r") {
    e.preventDefault();
    if (!running.value) run();
  }
}
let active = false;
function attach(on: boolean) {
  if (on === active) return;
  active = on;
  if (on) window.addEventListener("keydown", keys);
  else window.removeEventListener("keydown", keys);
}
onMounted(() => attach(true));
onActivated(() => attach(true));
onDeactivated(() => attach(false));
onBeforeUnmount(() => attach(false));
</script>

<template>
  <div class="tests">
    <div class="main">
      <Panel :title="t('Сценарій', 'Script')" class="script">
        <template #trailing>
          <Transition name="swap" mode="out-in">
            <button v-if="running" key="stop" class="btn stop" @click="stop">
              <Square :size="10" fill="currentColor" />
              {{ t("Зупинити", "Stop") }}
            </button>
            <button v-else key="run" class="btn primary" :disabled="!canRun" :title="shortcut" @click="run">
              <Play :size="11" fill="currentColor" />
              {{ t("Запустити", "Run") }}
            </button>
          </Transition>
        </template>
        <ScriptEditor
          v-model="script"
          :errors="errors.map((e) => e.line)"
          :disabled="running"
          :current="current"
          @blur="save"
        />
        <TransitionGroup name="err" tag="div" class="errors">
          <div v-for="e in errors" :key="e.line + e.msg" class="error">
            {{ t("Рядок ", "Line ") + `${e.line}: ${e.msg}` }}
          </div>
        </TransitionGroup>
      </Panel>

      <Panel :title="t('Результати', 'Results')" class="results">
        <template #trailing>
          <Transition name="swap" mode="out-in">
            <span
              v-if="summary"
              :key="`${summary.passed}/${summary.failed}`"
              class="summary digits"
              :class="summary.failed === 0 ? 'ok' : 'bad'"
            >
              ✓ {{ summary.passed }}&nbsp;&nbsp;&nbsp;✗ {{ summary.failed }}
            </span>
            <span v-else-if="running" key="spin" class="spinner" />
          </Transition>
          <button class="btn" :disabled="results.length === 0" @click="report">
            <FileDown :size="12" />
            {{ t("Звіт CSV", "CSV report") }}
          </button>
        </template>
        <ResultsTable :results="results" :running="running" :min-rows="6" />
      </Panel>
    </div>

    <Panel :title="t('Синтаксис', 'Syntax')" class="syntax">
      <pre class="mono">{{ SYNTAX }}</pre>
    </Panel>
  </div>
</template>

<style scoped>
.tests {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 280px;
  gap: 14px;
  align-items: start;
}
.main {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-width: 0;
}
.script {
  min-height: 0;
}
.errors {
  display: flex;
  flex-direction: column;
  gap: 2px;
}
.errors:empty {
  display: none;
}
.error {
  color: var(--red);
  font-size: 11.5px;
}
.syntax pre {
  margin: 0;
  font-size: 12px;
  line-height: 1.6;
  color: var(--text);
  user-select: text;
  -webkit-user-select: text;
  white-space: pre;
  overflow-x: auto;
}
.btn.primary {
  background: var(--accent);
}
.btn.stop {
  background: var(--red);
  color: #fff;
}
.summary {
  font-size: 13px;
  font-weight: 700;
  margin-right: 4px;
}
.summary.ok {
  color: var(--green);
}
.summary.bad {
  color: var(--red);
}
.spinner {
  width: 14px;
  height: 14px;
  border-radius: 50%;
  border: 2px solid rgba(255, 255, 255, 0.15);
  border-top-color: var(--accent);
  animation: spin 0.8s linear infinite;
  margin-right: 4px;
}
@keyframes spin {
  to {
    transform: rotate(360deg);
  }
}
.swap-enter-active,
.swap-leave-active {
  transition: opacity 0.15s var(--ease), transform 0.15s var(--ease);
}
.swap-enter-from,
.swap-leave-to {
  opacity: 0;
  transform: scale(0.92);
}
.err-enter-active,
.err-leave-active {
  transition: opacity 0.2s var(--ease), transform 0.2s var(--ease);
}
.err-enter-from,
.err-leave-to {
  opacity: 0;
  transform: translateY(-3px);
}
</style>
