<!-- The meter: model, firmware, port, how readings arrive, battery and load;
     connect / disconnect. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import { Link2, Unlink } from "lucide-vue-next";
import { connected, flash, store } from "../../store";
import { t } from "../../i18n";
import { si } from "../../units";
import Panel from "../../components/Panel.vue";
import { api, errorText } from "../../api";

const s = computed(() => store.state);
const busy = ref(false);

const rows = computed(() => {
  const st = s.value;
  const on = connected();
  const out: [string, string | null][] = [
    [t("Модель", "Model"), st?.idn ? `${st.idn.model} ${st.idn.hw}` : null],
    [t("Прошивка", "Firmware"), st?.idn?.version ?? null],
    [t("Порт", "Port"), on ? st!.port : null],
    [t("Показання", "Readings"), on ? (st!.streaming ? t("потік (MEAS:STREAM)", "stream (MEAS:STREAM)") : t("опитування", "polling")) : null],
  ];
  const sys = st?.system;
  if (sys) {
    out.push([t("Батарея", "Battery"), `${sys.batteryPct}% · ${si(sys.batteryMv / 1000, "V")}${sys.charging ? t(" · заряджається", " · charging") : ""}`]);
    out.push([t("Завантаження CPU", "CPU load"), `${Math.trunc(sys.loadPct)}% (` + t("пік", "peak") + ` ${Math.trunc(sys.peakPct)}%)`]);
    out.push([t("Рендер", "Render"), `${sys.renderMs.toFixed(1)} ms`]);
    if (sys.frameMs > 0) out.push([t("Кадр осцилографа", "Scope frame"), `${sys.frameMs.toFixed(0)} ms`]);
  }
  return out;
});

async function toggle() {
  busy.value = true;
  try {
    await api.section("system", { op: connected() ? "disconnect" : "connect" });
  } catch (e) {
    const text = errorText(e);
    flash(text === "Meter not found" ? t("Прилад не знайдено", "Meter not found") : text, true);
  }
  busy.value = false;
}
</script>

<template>
  <Panel :title="t('Прилад', 'Meter')">
    <div class="grid">
      <template v-for="[k, v] in rows" :key="k">
        <span class="k">{{ k }}</span>
        <span class="v mono" :class="{ none: v == null }">
          <Transition name="val" mode="out-in"><span :key="v ?? '—'">{{ v ?? "—" }}</span></Transition>
        </span>
      </template>
    </div>
    <div class="row foot">
      <button class="btn" :disabled="busy || s?.state === 'connecting'" @click="toggle">
        <component :is="connected() ? Unlink : Link2" :size="12" />
        {{ connected() ? t("Відключити", "Disconnect") : t("Підключити", "Connect") }}
      </button>
      <Transition name="val">
        <span v-if="s?.lastError && !connected()" class="error">{{ s.lastError }}</span>
      </Transition>
    </div>
  </Panel>
</template>

<style scoped>
.grid {
  display: grid;
  grid-template-columns: max-content 1fr;
  gap: 5px 22px;
  font-size: 13px;
}
.k {
  color: var(--text-2);
}
.v {
  font-size: 12.5px;
  user-select: text;
  -webkit-user-select: text;
  min-width: 0;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}
.v.none {
  color: var(--text-3);
}
.foot {
  margin-top: 2px;
}
.error {
  color: var(--red);
  font-size: 11.5px;
  display: -webkit-box;
  -webkit-line-clamp: 2;
  -webkit-box-orient: vertical;
  overflow: hidden;
}
.val-enter-active,
.val-leave-active {
  transition: opacity 0.18s var(--ease);
}
.val-enter-from,
.val-leave-to {
  opacity: 0;
}
</style>
