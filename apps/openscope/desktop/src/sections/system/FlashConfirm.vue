<!-- "Flash the meter?": what happens, the administrator / UAC prompt, and a
     warning not to unplug USB. A sheet over a dimmed window. -->
<script setup lang="ts">
import { onBeforeUnmount, onMounted } from "vue";
import { Cpu, TriangleAlert } from "lucide-vue-next";
import { t } from "../../i18n";

defineProps<{ file: string; info: string; selfBoot: boolean }>();
const emit = defineEmits<{ go: []; close: [] }>();

function key(e: KeyboardEvent) {
  if (e.key === "Escape") emit("close");
}
onMounted(() => window.addEventListener("keydown", key));
onBeforeUnmount(() => window.removeEventListener("keydown", key));
</script>

<template>
  <div class="backdrop" @click.self="emit('close')">
    <div class="sheet" role="dialog" aria-modal="true">
      <div class="icon"><Cpu :size="26" :stroke-width="1.6" /></div>
      <h2>{{ t("Прошити прилад?", "Flash the meter?") }}</h2>
      <div class="file mono">{{ file }}</div>
      <div class="info mono">{{ info }}</div>
      <p>
        {{ t("Прилад перейде в режим оновлення (завантажувач), образ буде записано на його диск FNIRSI IAP, після чого прилад перезапуститься з новою прошивкою.",
             "The meter restarts into its bootloader, the image is written to its FNIRSI IAP drive, and the meter restarts with the new firmware.") }}
      </p>
      <p v-if="!selfBoot" class="warn">
        {{ t("Прилад не може сам перейти в режим оновлення: вимкніть його, затисніть MENU і натисніть живлення (USB підключено).",
             "The meter cannot enter update mode by itself: power it off, hold MENU and press Power with USB connected.") }}
      </p>
      <p>
        {{ t("Система попросить пароль адміністратора (macOS, Linux) або підтвердження UAC (Windows): без нього запис на диск неможливий.",
             "The system will ask for an administrator password (macOS, Linux) or a UAC confirmation (Windows): writing to the drive needs it.") }}
      </p>
      <p class="strong">
        <TriangleAlert :size="13" />
        {{ t("Не від'єднуйте USB під час запису.", "Do not unplug USB while writing.") }}
      </p>
      <div class="buttons">
        <button class="btn" @click="emit('close')">{{ t("Скасувати", "Cancel") }}</button>
        <button class="btn flash" autofocus @click="emit('go')">{{ t("Прошити", "Flash") }}</button>
      </div>
    </div>
  </div>
</template>

<style scoped>
.backdrop {
  position: fixed;
  inset: 0;
  z-index: 50;
  background: rgba(0, 0, 0, 0.45);
  backdrop-filter: blur(2px);
  display: grid;
  place-items: center;
  padding: 24px;
}
.sheet {
  width: min(460px, 100%);
  background: #2b2b2b;
  border: 1px solid rgba(255, 255, 255, 0.1);
  border-radius: 14px;
  box-shadow: 0 24px 60px rgba(0, 0, 0, 0.55), 0 0 0 0.5px rgba(0, 0, 0, 0.8);
  padding: 22px 22px 18px;
  display: flex;
  flex-direction: column;
  gap: 8px;
}
.icon {
  width: 46px;
  height: 46px;
  border-radius: 12px;
  display: grid;
  place-items: center;
  color: var(--orange);
  background: color-mix(in srgb, var(--orange) 16%, transparent);
  margin-bottom: 4px;
}
h2 {
  margin: 0;
  font-size: 15px;
  font-weight: 700;
}
.file {
  font-size: 12px;
}
.info {
  font-size: 11.5px;
  color: var(--text-2);
  margin-bottom: 4px;
}
p {
  margin: 0;
  font-size: 12.5px;
  line-height: 1.45;
  color: #d4d4d4;
}
.warn {
  color: var(--yellow);
}
.strong {
  font-weight: 650;
  color: var(--text);
  display: flex;
  align-items: center;
  gap: 6px;
}
.buttons {
  display: flex;
  justify-content: flex-end;
  gap: 8px;
  margin-top: 10px;
}
.btn.flash {
  background: var(--orange);
  color: #000;
}
.btn.flash:hover {
  filter: brightness(1.08);
  background: var(--orange);
}
</style>
