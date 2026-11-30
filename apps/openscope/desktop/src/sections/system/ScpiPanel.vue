<!-- The SCPI server for PyVISA: port, network access, the VISA address. -->
<script setup lang="ts">
import { computed } from "vue";
import { store } from "../../store";
import { t } from "../../i18n";
import Panel from "../../components/Panel.vue";
import Switch from "../../components/Switch.vue";
import { saveSettings, sys, toggleServer } from "./backend";

const info = computed(() => sys.status?.scpi ?? null);
const running = computed({
  get: () => !!info.value,
  set: (on: boolean) => toggleServer("scpi", on),
});

function port(e: Event) {
  const v = Math.round(Number((e.target as HTMLInputElement).value));
  if (v >= 1 && v <= 65535) saveSettings({ scpi_port: v });
}
</script>

<template>
  <Panel :title="t('SCPI-сервер (PyVISA)', 'SCPI server (PyVISA)')">
    <template #trailing>
      <span v-if="sys.busy.scpi" class="spinner" />
      <Switch v-model="running" :disabled="sys.busy.scpi" />
    </template>
    <div class="row">
      <span class="weak">{{ t("Порт", "Port") }}</span>
      <input type="number" min="1" max="65535" class="port" :value="store.settings.scpi_port ?? 5025" :disabled="running" @change="port" />
      <label class="check">
        <input
          type="checkbox"
          :checked="store.settings.scpi_network"
          :disabled="running"
          @change="saveSettings({ scpi_network: ($event.target as HTMLInputElement).checked })"
        />
        {{ t("доступ з мережі", "network access") }}
      </label>
    </div>
    <Transition name="grow">
      <div v-if="info" class="address">
        <span class="mono sel">TCPIP::{{ info.host }}::{{ info.port }}::SOCKET</span>
        <span v-if="info.clients > 0" class="weak">· {{ info.clients }}</span>
      </div>
    </Transition>
    <div class="note">
      {{ t("Відповідь мають лише запити з «?», помилки — SYST:ERR?. BOOTLOADER заборонено.",
           "Only queries (with “?”) are answered, errors via SYST:ERR?. BOOTLOADER is refused.") }}
    </div>
  </Panel>
</template>

<style scoped src="./servers.css"></style>
