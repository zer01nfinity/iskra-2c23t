<!-- Multimeter tools: component sorting (firmware u9), threshold alarms, the
     CSV recorder and the battery discharge test. The tools run in the
     backend, so they keep working with the window closed. -->
<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref, watch } from "vue";
import { Circle, Square } from "lucide-vue-next";
import { api, errorText } from "../api";
import { connected, flash, store } from "../store";
import { t } from "../i18n";
import { si } from "../units";
import Panel from "../components/Panel.vue";
import Switch from "../components/Switch.vue";
import Segmented from "../components/Segmented.vue";

const status = ref<any>(null);
const sort = ref<any>(null);
const tol = ref("5");
const low = ref("4.9");
const high = ref("5.1");
const note = ref("");
const current = ref(false);
const load = ref(10);
const cutoff = ref(3.0);

async function tool(req: Record<string, unknown>) {
  try {
    const r = await api.dmmTool(req);
    if (r && "recorder" in r) status.value = r;
    return r;
  } catch (e) {
    flash(errorText(e), true);
    return null;
  }
}

const timer = window.setInterval(() => tool({ op: "status" }), 1000);
onMounted(() => tool({ op: "status" }));
onUnmounted(() => clearInterval(timer));

// sorting follows the reading
let sortBusy = false;
watch(
  () => store.reading?.reading.value,
  async () => {
    if (!store.state?.caps.u9 || !connected() || sortBusy) return;
    sortBusy = true;
    sort.value = await tool({ op: "sort" });
    sortBusy = false;
  },
);
async function setTol(v: string) {
  tol.value = v;
  sort.value = await tool({ op: "tolerance", value: v });
}

const alarmOn = computed({
  get: () => !!status.value?.alarm.enabled,
  set: (v: boolean) => tool({ op: "alarm", enabled: v, low: low.value, high: high.value }),
});
const applyAlarm = () => tool({ op: "alarm", enabled: alarmOn.value, low: low.value, high: high.value });

async function setSetting(key: string, v: boolean) {
  store.settings = await api.setSettings({ [key]: v });
}

async function saveCsv(op: string) {
  const r = await tool({ op });
  if (r?.csv) {
    const name = await api.saveText(r.name, r.csv, "csv");
    if (name) flash(t("Збережено: ", "Saved: ") + name);
  }
}

async function mark() {
  await tool({ op: "recorderMark", text: note.value });
  note.value = "";
}

const verdict = computed(() => {
  const v = sort.value?.verdict;
  if (!v || v === "NONE") return null;
  return {
    text: v === "PASS" ? t("ГОДЕН", "PASS") : v === "LOW" ? t("МАЛО", "LOW") : t("БАГАТО", "HIGH"),
    color: v === "PASS" ? "var(--green)" : "var(--red)",
  };
});
const rec = computed(() => status.value?.recorder);
const bat = computed(() => status.value?.battery);
</script>

<template>
  <Panel v-if="store.state?.caps.u9" :title="t('Сортування деталей', 'Component sorting')">
    <label class="row">
      <span>{{ t("Допуск", "Tolerance") }}</span>
      <select :value="tol" class="grow" @change="setTol(($event.target as HTMLSelectElement).value)">
        <option v-for="v in ['OFF', '0.5', '1', '2', '5', '10', '20']" :key="v" :value="v">
          {{ v === "OFF" ? t("вимк", "off") : `${v} %` }}
        </option>
      </select>
    </label>
    <div v-if="verdict" class="row">
      <span class="verdict" :style="{ background: verdict.color }">{{ verdict.text }}</span>
      <span class="digits">Δ {{ sort.deviation ?? "—" }}</span>
    </div>
    <div v-else class="caption">
      {{ t("Увімкніть REL на еталонній деталі, потім прикладайте інші.", "Turn REL on with a good part, then probe the others.") }}
    </div>
    <div v-if="sort?.eseries" class="mono">{{ sort.eseries }}</div>
    <div v-if="sort?.breaks" class="mono">{{ t("Обриви: ", "Breaks: ") }}{{ sort.breaks }}</div>
  </Panel>

  <Panel :title="t('Пороги', 'Alarms')">
    <template #trailing><Switch v-model="alarmOn" /></template>
    <div class="two">
      <label class="col tight">
        <span class="caption">{{ t("нижче за", "below") }}</span>
        <input v-model="low" type="text" placeholder="4.9" @change="applyAlarm" />
      </label>
      <label class="col tight">
        <span class="caption">{{ t("вище за", "above") }}</span>
        <input v-model="high" type="text" placeholder="5.1" @change="applyAlarm" />
      </label>
    </div>
    <div class="row small">
      <label class="row"><input type="checkbox" :checked="store.settings.alarm_sound"
          @change="setSetting('alarm_sound', ($event.target as HTMLInputElement).checked)" />{{ t("звук", "sound") }}</label>
      <label class="row"><input type="checkbox" :checked="store.settings.alarm_notify"
          @change="setSetting('alarm_notify', ($event.target as HTMLInputElement).checked)" />{{ t("сповіщення", "notification") }}</label>
    </div>
    <template v-if="status?.alarm.enabled">
      <div class="state" :class="status.alarm.state">
        {{ status.alarm.state === "ok" ? t("у межах", "within limits") : status.alarm.state === "low" ? t("НИЖЧЕ", "LOW") : t("ВИЩЕ", "HIGH") }}
      </div>
      <div class="caption">
        {{ t("Префікси: 4.9, 10k, 250m · величина береться з поточного показання.", "Prefixes: 4.9, 10k, 250m · the quantity follows the current reading.") }}
      </div>
    </template>
  </Panel>

  <Panel :title="t('Запис', 'Recording')">
    <div class="row">
      <button class="btn" :class="{ rec: rec?.active }" @click="tool({ op: 'recorderToggle' })">
        <Square v-if="rec?.active" :size="11" fill="currentColor" />
        <Circle v-else :size="12" />
        {{ rec?.active ? t("Стоп", "Stop") : t("Записати", "Record") }}
      </button>
      <span class="caption mono">{{ rec?.count ?? 0 }} {{ t("точок", "points") }} · {{ rec?.duration ?? "00:00:00" }}</span>
    </div>
    <div class="row">
      <input v-model="note" class="grow" type="text" :placeholder="t('нотатка', 'note')" @keydown.enter="mark" />
      <button class="btn" :disabled="!rec?.active" @click="mark">{{ t("Мітка", "Mark") }}</button>
    </div>
    <div class="row">
      <button class="btn" :disabled="!rec?.count" @click="saveCsv('recorderCsv')">{{ t("Зберегти CSV", "Save CSV") }}</button>
      <button class="btn" :disabled="!rec?.count" @click="tool({ op: 'recorderClear' })">{{ t("Очистити", "Clear") }}</button>
    </div>
  </Panel>

  <Panel :title="t('Тест розряду батареї', 'Battery discharge test')">
    <Segmented
      v-model="current"
      :options="[
        { value: false, label: t('напруга на R', 'voltage on R') },
        { value: true, label: t('струм (A)', 'current (A)') },
      ]"
    />
    <div class="row">
      <template v-if="!current">
        <span class="weak">R, Ω</span>
        <input v-model.number="load" type="number" min="0.1" step="0.1" style="width: 70px" :disabled="bat?.active" />
      </template>
      <span class="weak">{{ t("відсічка, В", "cut-off, V") }}</span>
      <input v-model.number="cutoff" type="number" step="0.1" style="width: 64px" :disabled="bat?.active" />
    </div>
    <div class="row">
      <button
        class="btn"
        :class="{ rec: bat?.active }"
        @click="bat?.active ? tool({ op: 'batteryStop' }) : tool({ op: 'batteryStart', current, load, cutoff })"
      >
        {{ bat?.active ? t("Стоп", "Stop") : t("Почати", "Start") }}
      </button>
      <button class="btn" :disabled="!bat?.rows" @click="saveCsv('batteryCsv')">CSV</button>
    </div>
    <div v-if="bat?.started" class="grid2 mono small">
      <span class="weak">mAh</span><span>{{ bat.mAh.toFixed(1) }}</span>
      <span class="weak">Wh</span><span>{{ bat.wh.toFixed(3) }}</span>
      <template v-if="bat.volts != null">
        <span class="weak">U</span><span>{{ si(bat.volts, "V") }}</span>
        <span class="weak">I</span><span>{{ si(bat.amps, "A") }}</span>
      </template>
      <span class="weak">{{ t("час", "time") }}</span><span>{{ bat.elapsed }}</span>
    </div>
    <div v-if="bat?.cutoff" class="ok">{{ t("Досягнуто відсічки", "Cut-off reached") }}</div>
  </Panel>
</template>

<style scoped>
.grow {
  flex: 1;
  min-width: 0;
}
.two {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 10px;
}
.tight {
  gap: 3px;
  min-width: 0;
}
.tight input {
  width: 100%;
}
.verdict {
  color: #000;
  font-weight: 700;
  padding: 2px 10px;
  border-radius: 5px;
}
.state {
  font-weight: 700;
  font-size: 15px;
  color: var(--red);
}
.state.ok {
  color: var(--green);
}
.btn.rec {
  background: var(--red);
  color: #fff;
}
.ok {
  color: var(--green);
}
label.row {
  gap: 5px;
}
</style>
