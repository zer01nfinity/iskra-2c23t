<!-- MQTT: broker, prefix, TLS, login (the password stays in memory only),
     the publish interval, and the publisher's state line. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import { store } from "../../store";
import { t } from "../../i18n";
import Panel from "../../components/Panel.vue";
import Switch from "../../components/Switch.vue";
import { saveSettings, sys, toggleServer } from "./backend";

const password = ref("");
const status = computed(() => sys.status?.mqtt ?? null);
const running = computed({
  get: () => !!status.value && status.value.state !== "off",
  set: (on: boolean) => toggleServer("mqtt", on, on && password.value ? { password: password.value } : {}),
});
const prefix = computed(() => store.settings.mqtt_prefix || "openscope");
const line = computed(() => {
  const s = status.value;
  if (!s) return "";
  return `${s.state}${s.broker ? ` · ${s.broker}` : ""} · ${s.sent}${s.error ? ` · ${s.error}` : ""}`;
});
const intervalLabel = computed(() => t("Інтервал: ", "Interval: ").trim().replace(/:$/, ""));

function text(key: string, e: Event) {
  saveSettings({ [key]: (e.target as HTMLInputElement).value.trim() });
}
function num(key: string, e: Event, min: number, max: number, int = true) {
  let v = Number((e.target as HTMLInputElement).value);
  if (!isFinite(v)) return;
  if (int) v = Math.round(v);
  saveSettings({ [key]: Math.min(max, Math.max(min, v)) });
}
</script>

<template>
  <Panel title="MQTT">
    <template #trailing>
      <span v-if="sys.busy.mqtt" class="spinner" />
      <Switch v-model="running" :disabled="sys.busy.mqtt" />
    </template>
    <div class="form">
      <span class="weak">{{ t("Брокер", "Broker") }}</span>
      <input type="text" placeholder="192.168.1.10" :value="store.settings.mqtt_host" :disabled="running" @change="text('mqtt_host', $event)" />
      <input type="number" class="port" placeholder="1883" :value="store.settings.mqtt_port ?? 1883" :disabled="running"
        @change="num('mqtt_port', $event, 1, 65535)" />

      <span class="weak">{{ t("Префікс", "Prefix") }}</span>
      <input type="text" placeholder="openscope" :value="store.settings.mqtt_prefix ?? 'openscope'" :disabled="running" @change="text('mqtt_prefix', $event)" />
      <label class="check">
        <input type="checkbox" :checked="store.settings.mqtt_tls" :disabled="running"
          @change="saveSettings({ mqtt_tls: ($event.target as HTMLInputElement).checked })" />
        TLS
      </label>

      <span class="weak">{{ t("Логін", "User") }}</span>
      <input type="text" :value="store.settings.mqtt_user" :disabled="running" @change="text('mqtt_user', $event)" />
      <input v-model="password" type="password" class="pass" :placeholder="t('пароль', 'password')" :disabled="running" />

      <span class="weak">{{ intervalLabel }}</span>
      <span class="row interval">
        <input type="number" class="port" min="0" max="3600" step="0.1" :value="store.settings.mqtt_interval_s ?? 1" :disabled="running"
          @change="num('mqtt_interval_s', $event, 0, 3600, false)" />
        <span class="weak">s</span>
      </span>
    </div>
    <Transition name="grow">
      <div v-if="store.settings.mqtt_user" class="note">
        {{ t("Пароль не зберігається: лише до закриття програми.", "The password is not saved: it is kept only until the app quits.") }}
      </div>
    </Transition>
    <div v-if="status" class="state" :class="{ bad: !!status.error }">
      <span class="led" :class="status.state" />
      <span class="mono">{{ line }}</span>
    </div>
    <div class="topics mono">{{ prefix }}/reading · {{ prefix }}/status · {{ prefix }}/online</div>
  </Panel>
</template>

<style scoped src="./servers.css"></style>
<style scoped>
.form {
  display: grid;
  grid-template-columns: max-content minmax(0, 1fr) 110px;
  gap: 7px 10px;
  align-items: center;
  font-size: 13px;
}
.form input[type="text"],
.form input[type="password"] {
  width: 100%;
  min-width: 0;
}
.form .port {
  width: 100%;
}
.interval .port {
  width: 80px;
}
.state {
  display: flex;
  align-items: center;
  gap: 7px;
  font-size: 11.5px;
  color: var(--text-2);
}
.state.bad {
  color: var(--red);
}
.state .mono {
  font-family: var(--font);
  font-variant-numeric: tabular-nums;
  font-weight: 550;
}
.led {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background: var(--text-3);
  transition: background 0.3s, box-shadow 0.3s;
}
.led.on {
  background: var(--green);
  box-shadow: 0 0 6px var(--green);
}
.led.connecting,
.led.waiting {
  background: var(--yellow);
  animation: pulse 1.2s ease-in-out infinite;
}
@keyframes pulse {
  50% {
    opacity: 0.35;
  }
}
.topics {
  font-size: 11px;
  color: var(--text-2);
}
</style>
