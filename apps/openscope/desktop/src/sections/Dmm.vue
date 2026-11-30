<!-- Multimeter: the big reading, the functions, HOLD / REL / range, the
     meter's statistics, the trend (and histogram / Allan deviation) and the
     tools (sorting, alarms, recorder, battery test). -->
<script setup lang="ts">
import { computed, onActivated, onDeactivated, onMounted, onUnmounted, ref, watch } from "vue";
import { api } from "../api";
import { connected, run, store } from "../store";
import { fill, keyText, t } from "../i18n";
import { si, unitText } from "../units";
import Panel from "../components/Panel.vue";
import Chip from "../components/Chip.vue";
import Segmented from "../components/Segmented.vue";
import Chart from "../components/Chart.vue";
import RollingNumber from "../components/RollingNumber.vue";
import DmmTools from "./DmmTools.vue";

const modes = computed(() => [
  { id: "AUTO", symbol: "AUTO", sub: t("авто", "auto") },
  { id: "DCV", symbol: "V⎓", sub: t("пост. U", "DC volts") },
  { id: "ACV", symbol: "V∿", sub: t("змін. U", "AC volts") },
  { id: "RES", symbol: "Ω", sub: t("опір", "ohms") },
  { id: "DIODE", symbol: "▶|", sub: t("діод", "diode") },
  { id: "CAP", symbol: "⊣⊢", sub: t("ємність", "capacitance") },
  { id: "LIVE", symbol: "L", sub: t("фаза", "live wire") },
  { id: "TEMP", symbol: "°C", sub: t("темп.", "temperature") },
  { id: "DCMA", symbol: "mA⎓", sub: t("пост. mA", "DC mA") },
  { id: "ACMA", symbol: "mA∿", sub: t("змін. mA", "AC mA") },
  { id: "DC10A", symbol: "10A⎓", sub: t("пост. 10A", "DC 10 A") },
  { id: "AC10A", symbol: "10A∿", sub: t("змін. 10A", "AC 10 A") },
]);

const r = computed(() => (connected() ? store.reading : null));
const d = computed(() => r.value?.display);
const flags = computed(() => r.value?.reading.flags ?? { hold: false, rel: false, lock: false, hazard: 0 });
const stats = computed(() => r.value?.reading.stats ?? null);
const toneColor = computed(
  () =>
    ({ danger: "var(--red)", warn: "var(--yellow)", held: "var(--text-2)", ok: "var(--green)", "": "var(--text)" })[
      d.value?.tone ?? ""
    ],
);
const aux = computed(() => {
  const x = d.value;
  if (!x?.aux) return "";
  if (x.aux === "db") return `${x.dbv?.toFixed(2)} dBV   ${x.dbu?.toFixed(2)} dBu`;
  return keyText(x.aux);
});

// charts
const kind = ref<"trend" | "histogram" | "allan">("trend");
const windowS = ref(120);
const trend = ref({ t: [] as number[], v: [] as number[], base: "" });
const stat = ref<any>(null);
let timer = 0;

async function loadChart() {
  if (kind.value === "trend") {
    const h = await api.history(windowS.value);
    trend.value = { t: h.t.map((x) => x / 1000), v: h.v, base: h.base };
  } else {
    stat.value = await api.stats(kind.value);
  }
}
watch([kind, windowS], loadChart);
watch(() => store.readingSeq, () => {
  // a few charts per second are plenty
  if (!timer) timer = window.setTimeout(() => ((timer = 0), loadChart()), 300);
});
onMounted(loadChart);
onActivated(loadChart);
onDeactivated(() => clearTimeout(timer));
onUnmounted(() => clearTimeout(timer));

const clock = (s: number) => new Date(s * 1000).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", second: "2-digit" });
const histX = computed(() => (stat.value?.counts ?? []).map((_: number, i: number) => stat.value.min + (i + 0.5) * stat.value.width));
</script>

<template>
  <div class="dmm">
    <div class="left">
      <Panel bar accent="var(--amber)" class="readout">
        <div class="row">
          <span class="title digits">{{ d?.title ?? "—" }}</span>
          <div class="spacer" />
          <span class="range">{{ flags.lock ? t("ДІАПАЗОН ЗАФІКСОВАНО", "RANGE LOCKED") : t("АВТОДІАПАЗОН", "AUTO RANGE") }}</span>
        </div>
        <Transition name="pop">
          <button
            v-if="d?.alert"
            class="alert"
            :class="d.alertLevel ?? 'warn'"
            @click="d.alert === 'notDmm' && run('SCREEN DMM')"
          >
            {{ keyText(d.alert) }}
          </button>
        </Transition>
        <div class="value">
          <RollingNumber :text="d?.text ?? '----'" class="big" :style="{ color: toneColor }" />
          <span class="unit">{{ d?.unit }}</span>
        </div>
        <div class="row foot">
          <span class="aux">{{ aux }}</span>
          <div class="spacer" />
          <span class="caption mono">{{ fill(t("%.1f вим./с", "%.1f rdg/s"), store.state?.rate ?? 0) }}</span>
        </div>
      </Panel>

      <Panel class="charts">
        <div class="row">
          <Segmented
            v-model="kind"
            :options="[
              { value: 'trend', label: t('Тренд', 'Trend') },
              { value: 'histogram', label: t('Гістограма', 'Histogram') },
              { value: 'allan', label: t('Аллан', 'Allan') },
            ]"
            style="width: 280px"
          />
          <div class="spacer" />
          <Segmented
            v-if="kind === 'trend'"
            v-model="windowS"
            :options="[
              { value: 30, label: '30 c' },
              { value: 120, label: t('2 хв', '2 min') },
              { value: 600, label: t('10 хв', '10 min') },
              { value: 0, label: t('усе', 'all') },
            ]"
            style="width: 240px"
          />
        </div>
        <div class="plot">
          <Chart
            v-if="kind === 'trend'"
            :x="trend.t"
            :y="trend.v"
            :y-format="(v) => si(v, trend.base)"
            :x-format="clock"
            :empty="t('Немає показань', 'No readings yet')"
          />
          <template v-else-if="kind === 'histogram'">
            <Chart
              kind="bars"
              :x="histX"
              :y="stat?.counts ?? []"
              :bar-width="stat?.width"
              :x-format="(v) => si(v, stat?.base ?? '')"
              :y-format="(v) => String(Math.round(v))"
              :empty="t('Замало показань', 'Not enough readings')"
            />
            <div v-if="stat" class="caption mono">
              n = {{ stat.n }} &nbsp; μ = {{ si(stat.mean, stat.base) }} &nbsp; σ = {{ si(stat.std, stat.base) }}
            </div>
          </template>
          <template v-else>
            <Chart
              :x="stat?.tau ?? []"
              :y="stat?.adev ?? []"
              log-x
              log-y
              dots
              :x-format="(v) => `${Number(v.toPrecision(2))} s`"
              :y-format="(v) => si(v, stat?.base ?? '', 2)"
              :empty="t('Замало показань для девіації Аллана', 'Not enough readings for the Allan deviation')"
            />
            <div v-if="stat" class="caption mono">
              σ(τ) &nbsp; τ₀ {{ si(stat.tau0, "s") }}
              <template v-if="stat.driftPerHour != null">
                &nbsp; {{ t("дрейф ", "drift ") }}{{ si(stat.driftPerHour, stat.base) }}/{{ t("год", "h") }}
              </template>
            </div>
          </template>
        </div>
      </Panel>
    </div>

    <div class="right">
      <Panel :title="t('Функція', 'Function')">
        <div class="grid4">
          <Chip
            v-for="m in modes"
            :key="m.id"
            :title="m.symbol"
            :subtitle="m.sub"
            :on="r?.reading.mode === m.id"
            :disabled="!connected()"
            @click="run(`MEAS:MODE ${m.id}`)"
          />
        </div>
      </Panel>
      <Panel :title="t('Керування', 'Controls')">
        <div class="grid3">
          <Chip :title="t('ФІКСАЦІЯ', 'HOLD')" :on="flags.hold" accent="var(--cyan)" :disabled="!connected()"
            @click="run(`MEAS:HOLD ${flags.hold ? 'OFF' : 'ON'}`)" />
          <Chip :title="t('ВІДНОСНО', 'REL')" :on="flags.rel" accent="var(--cyan)" :disabled="!connected()"
            @click="run(`MEAS:REL ${flags.rel ? 'OFF' : 'ON'}`)" />
          <Chip :title="t('ДІАПАЗОН', 'RANGE')" :on="flags.lock" accent="var(--cyan)" :disabled="!connected()"
            @click="run(`MEAS:LOCK ${flags.lock ? 'OFF' : 'ON'}`)" />
        </div>
      </Panel>
      <Panel :title="t('Статистика', 'Statistics')">
        <template #trailing>
          <button class="link" :disabled="!connected()" @click="run('MEAS:STAT:RESET')">{{ t("скинути", "reset") }}</button>
        </template>
        <div class="stats">
          <span class="k">{{ t("МІН", "MIN") }}</span>
          <span class="v digits">{{ stats ? `${stats.min} ${unitText(stats.unit)}` : "—" }}</span>
          <span class="k">{{ t("СЕР", "AVG") }}</span>
          <span class="v digits">{{ stats ? `${stats.avg} ${unitText(stats.unit)}` : "—" }}</span>
          <span class="k">{{ t("МАКС", "MAX") }}</span>
          <span class="v digits">{{ stats ? `${stats.max} ${unitText(stats.unit)}` : "—" }}</span>
          <span class="k">N</span>
          <span class="v digits">{{ stats?.count ?? "—" }}</span>
        </div>
      </Panel>
      <DmmTools />
    </div>
  </div>
</template>

<style scoped>
.dmm {
  display: flex;
  gap: 14px;
  height: 100%;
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
  overflow-y: auto;
  margin-right: -6px;
  padding-right: 6px;
}
.title {
  font-size: 28px;
  color: var(--amber);
}
.range {
  font-size: 11px;
  font-weight: 700;
  letter-spacing: 0.08em;
  color: var(--text-2);
}
.alert {
  align-self: flex-start;
  border: 0;
  border-radius: 5px;
  padding: 4px 10px;
  font-weight: 650;
  color: #000;
  cursor: pointer;
}
.alert.warn {
  background: var(--yellow);
}
.alert.danger {
  background: var(--red);
}
.value {
  display: flex;
  justify-content: flex-end;
  align-items: baseline;
  gap: 12px;
  min-height: 130px;
  padding-top: 6px;
}
.big {
  font-size: 112px;
  transition: color 0.3s;
}
.unit {
  font-size: 44px;
  font-weight: 700;
  color: var(--amber);
}
.aux {
  color: var(--cyan);
}
.charts {
  flex: 1;
  min-height: 280px;
}
.plot {
  flex: 1;
  display: flex;
  flex-direction: column;
  gap: 6px;
  min-height: 260px;
}
.grid4 {
  display: grid;
  grid-template-columns: repeat(4, 1fr);
  gap: 6px;
}
.grid3 {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 6px;
}
.stats {
  display: grid;
  grid-template-columns: auto 1fr auto 1fr;
  gap: 6px 10px;
  align-items: baseline;
}
.k {
  font-size: 11px;
  color: var(--text-2);
}
.v {
  font-size: 17px;
  text-align: right;
}
</style>
