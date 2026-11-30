<!-- Arbitrary waveform: an LTspice PWL or CSV file -> the generator's ARB
     buffer (firmware u9), with a preview of the bytes that will be sent and a
     progress bar while they go. -->
<script setup lang="ts">
import { onMounted, onUnmounted, ref, watch } from "vue";
import { api, errorText, on } from "../../api";
import { connected, flash, store } from "../../store";
import { t } from "../../i18n";
import Panel from "../../components/Panel.vue";
import ArbPreview from "./ArbPreview.vue";

const name = ref("");
const text = ref("");
const n = ref(1024);
const freqFromFile = ref(true);
const saveToDrive = ref(false);
const progress = ref<number | null>(null);
const bytes = ref<number[]>([]);

async function preview() {
  if (!text.value) {
    bytes.value = [];
    return;
  }
  try {
    const r = await api.section("generator", { op: "arb", name: name.value, text: text.value, n: n.value });
    bytes.value = r.bytes;
  } catch (e) {
    flash(errorText(e), true);
  }
}
watch(n, preview);

async function pick() {
  try {
    const r = await api.section("generator", { op: "pick" });
    if (!r) return;
    // parse first: a bad file keeps the previous one
    const p = await api.section("generator", { op: "arb", name: r.name, text: r.text, n: n.value });
    name.value = r.name;
    text.value = r.text;
    bytes.value = p.bytes;
  } catch (e) {
    flash(errorText(e), true);
  }
}

let unlisten: (() => void) | null = null;
onMounted(async () => {
  unlisten = await on<number>("arb-progress", (p) => {
    if (progress.value != null) progress.value = p;
  });
});
onUnmounted(() => unlisten?.());

async function upload() {
  progress.value = 0;
  try {
    const r = await api.section("generator", {
      op: "upload",
      name: name.value,
      text: text.value,
      n: n.value,
      save: saveToDrive.value,
      freqFromFile: freqFromFile.value,
    });
    if (r?.gen) store.device.gen = r.gen;
    progress.value = 1;
    await new Promise((res) => setTimeout(res, 250));
    flash(t("Форму завантажено", "Waveform uploaded") + (r?.saved ? ` · ${r.saved}` : ""));
  } catch (e) {
    flash(errorText(e), true);
  } finally {
    progress.value = null;
  }
}
</script>

<template>
  <Panel :title="t('Довільна форма (ARB)', 'Arbitrary waveform (ARB)')" accent="var(--violet)">
    <div class="caption">
      {{
        t(
          "LTspice PWL або CSV (один стовпець — відліки, два — час і значення) → буфер ARB генератора. Потрібна прошивка u9.",
          "LTspice PWL or CSV (one column: samples, two: time and value) → the generator's ARB buffer. Needs firmware u9.",
        )
      }}
    </div>
    <div class="body">
      <ArbPreview :bytes="bytes" :empty="t('Виберіть файл', 'Choose a file')" />
      <div class="opts">
        <label class="row">
          <span>{{ t("Точок", "Points") }}</span>
          <select v-model.number="n" class="points">
            <option v-for="v in [256, 512, 1024, 2048]" :key="v" :value="v">{{ v }}</option>
          </select>
        </label>
        <label class="row check"><input v-model="freqFromFile" type="checkbox" />{{ t("частота з файлу", "frequency from the file") }}</label>
        <label class="row check"><input v-model="saveToDrive" type="checkbox" />{{ t("зберегти на диск приладу", "save to the meter's drive") }}</label>
      </div>
    </div>
    <div class="row">
      <button class="btn" @click="pick">{{ t("Файл…", "File…") }}</button>
      <span class="caption name">{{ name }}<span v-if="bytes.length" class="mono"> · {{ bytes.length }}</span></span>
      <div class="spacer" />
      <Transition name="pop">
        <div v-if="progress != null" class="bar"><div :style="{ transform: `scaleX(${progress})` }" /></div>
      </Transition>
      <button
        class="btn primary"
        :disabled="!bytes.length || !connected() || !store.state?.caps.u9 || progress != null"
        @click="upload"
      >
        {{ t("Завантажити", "Upload") }}
      </button>
    </div>
  </Panel>
</template>

<style scoped>
.body {
  display: flex;
  gap: 14px;
  align-items: flex-start;
}
.opts {
  display: flex;
  flex-direction: column;
  gap: 8px;
  flex: none;
  font-size: 13px;
}
.points {
  width: 120px;
}
.check {
  gap: 7px;
}
.name {
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
  min-width: 0;
}
.bar {
  width: 100px;
  height: 6px;
  border-radius: 3px;
  background: #3a3a3a;
  overflow: hidden;
  flex: none;
}
.bar div {
  height: 100%;
  background: var(--violet);
  transform-origin: left;
  transition: transform 0.15s linear;
  box-shadow: 0 0 8px var(--violet);
}
</style>
