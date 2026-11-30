<!-- The oscilloscope's side panels: measurements, then the open view's panel
     (V-I tracer, power, decoder or Bode), the pass / fail mask and the
     references for the signal view, and the exports. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import { connected, flash, store } from "../../store";
import { t } from "../../i18n";
import { hz, si } from "../../units";
import Panel from "../../components/Panel.vue";
import Segmented from "../../components/Segmented.vue";
import Switch from "../../components/Switch.vue";
import {
  sc, loadBode, maskLearn, maskReset, refClear, refImport, refSave, refVisible, save, startVi, status, type Bus, type Meas,
} from "./state";

const emit = defineEmits<{ options: [] }>();

const m = computed(() => sc.capture?.meas ?? [null, null]);
const rows = computed(() => {
  const v = (f: (x: Meas) => string | null) => m.value.map((x) => (x ? f(x) ?? "—" : "—"));
  return [
    ["Vpp", v((x) => si(x.vpp, "V"))],
    ["Vrms", v((x) => si(x.rms, "V"))],
    [t("Середнє", "Mean"), v((x) => si(x.mean, "V"))],
    [t("Мін", "Min"), v((x) => si(x.min, "V"))],
    [t("Макс", "Max"), v((x) => si(x.max, "V"))],
    [t("Частота", "Freq"), v((x) => (x.freq != null ? hz(x.freq) : null))],
    [t("Заповн.", "Duty"), v((x) => (x.duty != null ? `${x.duty.toFixed(1)} %` : null))],
  ] as [string, string[]][];
});

const sum = computed(() => sc.xy?.summary ?? null);
const pw = computed(() => sc.power);
const powerRows = computed(() => {
  const p = pw.value;
  if (!p) return [];
  return [
    ["P сер", si(p.pAvg, "W")],
    ["P пік", si(p.pPeak, "W")],
    ["Vrms", si(p.vRms, "V")],
    ["Irms", si(p.iRms, "A")],
    ["S", si(p.apparent, "VA")],
    ["PF", p.pf != null ? p.pf.toFixed(3) : "—"],
    [t("Енергія", "Energy"), si(p.energy, "J")],
  ];
});

const demo = computed(() => !!store.state?.demo && connected());
const baudText = computed({
  get: () => (sc.baud ? String(sc.baud) : ""),
  set: (v: string) => {
    sc.baud = Math.max(0, parseInt(v, 10) || 0);
    emit("options");
  },
});
function setBus(b: Bus) {
  sc.bus = b;
  emit("options");
}

const file = ref<HTMLInputElement>();
async function importRefs(e: Event) {
  const f = (e.target as HTMLInputElement).files?.[0];
  if (!f) return;
  try {
    await refImport(await f.text());
  } catch (err) {
    flash(String(err), true);
  }
  (e.target as HTMLInputElement).value = "";
}

async function setDemoSignal(s: string) {
  await status({ op: "demoSignal", signal: s });
}
</script>

<template>
  <div class="side">
    <Panel :title="t('Вимірювання', 'Measurements')">
      <div class="meas mono">
        <span />
        <b class="ch1">CH1</b>
        <b class="ch2">CH2</b>
        <template v-for="[name, vals] in rows" :key="name">
          <span class="k">{{ name }}</span>
          <span class="v">{{ vals[0] }}</span>
          <span class="v">{{ vals[1] }}</span>
        </template>
      </div>
    </Panel>

    <TransitionGroup name="panel">
      <Panel v-if="sc.mode === 'xy'" key="vi" :title="t('Характериограф V-I', 'V-I curve tracer')">
        <label class="row">
          <span class="weak">{{ t("Шунт, Ω", "Shunt, Ω") }}</span>
          <input v-model.number="sc.shunt" type="number" min="0" placeholder="100" class="num" @change="emit('options')" />
        </label>
        <div><button class="btn" :disabled="!connected()" @click="startVi">{{ t("Запустити (синус 50 Гц)", "Start (50 Hz sine)") }}</button></div>
        <template v-if="sum">
          <div class="kind">{{ t("Тип", "Kind") }}: {{ sum.kind }}</div>
          <div class="digits big">R ≈ {{ si(sum.ohms, "Ω") }} &nbsp;r² {{ sum.r2.toFixed(3) }}</div>
          <div v-if="sum.kneeFwd != null" class="digits big">{{ t("Пряме коліно ", "Forward knee ") }}{{ si(sum.kneeFwd, "V") }}</div>
          <div v-if="sum.kneeRev != null" class="digits big">{{ t("Зворотне коліно ", "Reverse knee ") }}{{ si(sum.kneeRev, "V") }}</div>
        </template>
        <div class="caption">
          {{ t("CH1 — напруга на деталі, CH2 — на шунті до землі. Деталь знеструмлена!", "CH1 across the part, CH2 across the shunt to ground. The part must be unpowered!") }}
        </div>
      </Panel>

      <Panel v-if="sc.mode === 'power'" key="power" :title="t('Потужність CH1 × CH2', 'Power CH1 × CH2')">
        <label class="row">
          <span class="weak lw">{{ t("Щуп CH1", "CH1 probe") }}</span>
          <Segmented
            v-model="sc.probe"
            small
            :options="[{ value: 1, label: '×1' }, { value: 10, label: '×10' }]"
            style="width: 110px"
            @update:model-value="emit('options')"
          />
        </label>
        <label class="row">
          <span class="weak lw">{{ t("CH2, А/В", "CH2, A/V") }}</span>
          <input v-model.number="sc.ampsPerVolt" type="number" min="0" step="0.001" placeholder="0.01" class="num" @change="emit('options')" />
        </label>
        <div v-if="powerRows.length" class="grid2 digits pw">
          <template v-for="[k, v] in powerRows" :key="k">
            <span class="weak">{{ k }}</span><span>{{ v }}</span>
          </template>
        </div>
      </Panel>

      <Panel v-if="sc.mode === 'decoder'" key="dec" :title="t('Декодер', 'Decoder')">
        <Segmented
          :model-value="sc.bus"
          :options="[{ value: 'uart', label: 'UART' }, { value: 'i2c', label: 'I²C' }, { value: 'spi', label: 'SPI' }]"
          @update:model-value="setBus"
        />
        <Transition name="fade" mode="out-in">
          <div v-if="sc.bus === 'uart'" key="uart" class="col">
            <label class="row">
              <span class="weak lw">{{ t("Швидкість", "Baud") }}</span>
              <input v-model.lazy="baudText" type="text" class="num" :placeholder="t('авто', 'auto')" />
              <span v-if="sc.decoder?.baud && !sc.baud" class="caption mono">≈ {{ sc.decoder.baud.toLocaleString("uk") }}</span>
            </label>
            <label class="row">
              <span class="lw">{{ t("Парність", "Parity") }}</span>
              <select v-model="sc.parity" class="grow" @change="emit('options')">
                <option value="none">8N1</option>
                <option value="even">8E1</option>
                <option value="odd">8O1</option>
              </select>
            </label>
            <label class="row check">
              <input v-model="sc.invert" type="checkbox" @change="emit('options')" />{{ t("Інверсія", "Inverted") }}
            </label>
            <div class="caption">{{ t("Дані на CH1.", "Data on CH1.") }}</div>
          </div>
          <div v-else-if="sc.bus === 'i2c'" key="i2c" class="caption">SCL = CH1, SDA = CH2</div>
          <div v-else key="spi" class="col">
            <label class="row">
              <span class="lw">SPI mode</span>
              <Segmented
                v-model="sc.spiMode"
                small
                :options="[0, 1, 2, 3].map((v) => ({ value: v, label: String(v) }))"
                class="grow"
                @update:model-value="emit('options')"
              />
            </label>
            <div class="caption">CLK = CH1, MOSI = CH2</div>
          </div>
        </Transition>
        <div class="row">
          <button class="btn" @click="emit('options')">{{ t("Декодувати", "Decode") }}</button>
          <span class="caption">{{ sc.decoder?.count ?? 0 }} {{ t("кадрів", "frames") }}</span>
        </div>
        <label v-if="demo" class="row">
          <span class="lw">{{ t("Демо-сигнал", "Demo signal") }}</span>
          <select :value="sc.demoSignal ?? ''" class="grow" @change="setDemoSignal(($event.target as HTMLSelectElement).value)">
            <option v-for="s in sc.signals" :key="s" :value="s">{{ s }}</option>
          </select>
        </label>
      </Panel>

      <Panel v-if="sc.mode === 'bode'" key="bode" title="Bode">
        <div><button class="btn" :disabled="!connected()" @click="loadBode">{{ t("Оновити з приладу", "Reload from the meter") }}</button></div>
        <div v-if="sc.bode?.corner" class="digits corner">{{ t("−3 дБ ≈ ", "−3 dB ≈ ") }}{{ hz(sc.bode.corner) }}</div>
        <div class="caption">
          {{ t("Розгортку запускають на приладі: CH1 довго → ГРАФІК BODE.", "Start the sweep on the meter: hold CH1 → BODE PLOT.") }}
        </div>
      </Panel>

      <Panel v-if="sc.mode === 'signal'" key="mask" :title="t('Маска «годен / брак»', 'Pass / fail mask')">
        <label class="row">
          <span class="weak">{{ t("Допуск, мВ", "Tolerance, mV") }}</span>
          <input v-model.number="sc.maskTol" type="number" min="0" placeholder="100" class="num" />
        </label>
        <div class="row">
          <button class="btn" :disabled="!sc.capture" @click="maskLearn">{{ t("Вчити зразок", "Learn") }}</button>
          <button class="btn" @click="maskReset">{{ t("Скинути", "Reset") }}</button>
        </div>
        <Transition name="pop">
          <div v-if="sc.mask && sc.maskState" class="row verdict">
            <span class="pf" :class="{ fail: !sc.maskState.pass }">{{ sc.maskState.pass ? t("ГОДЕН", "PASS") : t("БРАК", "FAIL") }}</span>
            <div class="spacer" />
            <span class="digits">✓ {{ sc.maskState.passed }} &nbsp; ✗ {{ sc.maskState.failed }}</span>
          </div>
        </Transition>
      </Panel>

      <Panel v-if="sc.mode === 'signal'" key="refs" :title="t('Опорні сигнали', 'References')">
        <div class="row">
          <button v-for="s in ['A', 'B'] as const" :key="s" class="btn" :disabled="!sc.capture" @click="refSave(s)">
            <span class="swatch" :class="s" />→ REF {{ s }}
          </button>
        </div>
        <div class="row">
          <Switch :model-value="sc.refsVisible" :label="t('Показувати', 'Show')" @update:model-value="refVisible" />
          <div class="spacer" />
          <button class="btn" :disabled="!sc.refsAny" @click="refClear">{{ t("Очистити", "Clear") }}</button>
        </div>
        <div class="row">
          <button class="btn" :disabled="!sc.refsAny" @click="save({ op: 'refExport' }, 'json')">{{ t("Експорт", "Export") }}</button>
          <button class="btn" @click="file?.click()">{{ t("Імпорт…", "Import…") }}</button>
          <input ref="file" type="file" accept=".json,application/json" hidden @change="importRefs" />
        </div>
      </Panel>

      <Panel key="export" :title="t('Експорт', 'Export')">
        <div class="row wrap">
          <button class="btn" :disabled="!sc.capture" @click="save({ op: 'exportCsv' }, 'csv')">CSV</button>
          <button class="btn" :disabled="!sc.capture" @click="save({ op: 'exportPwl', ch: 1 }, 'pwl')">PWL CH1</button>
          <button class="btn" :disabled="!sc.capture" @click="save({ op: 'exportPwl', ch: 2 }, 'pwl')">PWL CH2</button>
          <button v-if="sc.hasBode" class="btn" @click="save({ op: 'exportBode' }, 'csv')">Bode CSV</button>
        </div>
        <div class="caption">
          {{ t("PWL — джерело для LTspice / ngspice: V1 in 0 PWL file=capture.pwl", "PWL is a source for LTspice / ngspice: V1 in 0 PWL file=capture.pwl") }}
        </div>
      </Panel>
    </TransitionGroup>
  </div>
</template>

<style scoped>
.side {
  display: flex;
  flex-direction: column;
  gap: 14px;
  position: relative;
}
.meas {
  display: grid;
  grid-template-columns: max-content max-content max-content;
  column-gap: 16px;
  gap: 5px 12px;
  font-size: 12px;
  align-items: baseline;
}
.meas b {
  text-align: right;
  font-weight: 700;
}
.ch1 {
  color: var(--ch1);
}
.ch2 {
  color: var(--ch2);
}
.k {
  color: var(--text-2);
  min-width: 64px;
  padding-right: 6px;
}
.v {
  text-align: right;
  white-space: nowrap;
}
.num {
  width: 90px;
}
.grow {
  flex: 1;
  min-width: 0;
}
.lw {
  min-width: 74px;
}
.wrap {
  flex-wrap: wrap;
}
.kind {
  font-weight: 700;
}
.big {
  font-size: 13px;
}
.corner {
  font-size: 15px;
  color: var(--cyan);
}
.pw {
  font-size: 13px;
  gap: 4px 14px;
}
.check {
  gap: 6px;
}
.verdict {
  font-size: 13px;
}
.pf {
  font-weight: 800;
  font-size: 15px;
  letter-spacing: 0.04em;
  color: var(--green);
  transition: color 0.2s;
}
.pf.fail {
  color: var(--red);
}
.swatch {
  width: 10px;
  height: 2px;
  border-radius: 1px;
  background: rgba(255, 255, 255, 0.5);
}
.swatch.B {
  background: rgba(175, 82, 222, 0.8);
}
.panel-move,
.panel-enter-active,
.panel-leave-active {
  transition: opacity 0.22s var(--ease), transform 0.25s var(--ease);
}
.panel-enter-from,
.panel-leave-to {
  opacity: 0;
  transform: translateX(10px);
}
.panel-leave-active {
  position: absolute;
  left: 0;
  right: 0;
}
input[type="number"]::-webkit-inner-spin-button {
  opacity: 0.4;
}
</style>
