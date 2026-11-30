<!-- System: the meter (firmware, battery, load), its data logger, firmware
     updates through the flasher, and the local servers (HTTP API, SCPI,
     MQTT). The servers live in the backend for the whole run. -->
<script setup lang="ts">
import { onActivated, onDeactivated, onMounted, onUnmounted } from "vue";
import DevicePanel from "./system/DevicePanel.vue";
import LoggerPanel from "./system/LoggerPanel.vue";
import FirmwarePanel from "./system/FirmwarePanel.vue";
import ApiPanel from "./system/ApiPanel.vue";
import ScpiPanel from "./system/ScpiPanel.vue";
import MqttPanel from "./system/MqttPanel.vue";
import { api } from "../api";
import { sys, listenSystem } from "./system/backend";

listenSystem();

// the servers' state (MQTT counts what it sends) every second while open
async function refresh() {
  try {
    sys.status = await api.section("system", { op: "status" });
  } catch {
    /* next time */
  }
}
let timer = 0;
function start() {
  clearInterval(timer);
  refresh();
  timer = window.setInterval(refresh, 1000);
}
onMounted(start);
onActivated(start);
onDeactivated(() => clearInterval(timer));
onUnmounted(() => clearInterval(timer));
</script>

<template>
  <div class="system">
    <div class="col">
      <DevicePanel />
      <LoggerPanel />
      <FirmwarePanel />
    </div>
    <div class="col">
      <ApiPanel />
      <ScpiPanel />
      <MqttPanel />
    </div>
  </div>
</template>

<style scoped>
.system {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 14px;
  align-items: start;
}
.col {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-width: 0;
}
@media (max-width: 860px) {
  .system {
    grid-template-columns: minmax(0, 1fr);
  }
}
</style>
