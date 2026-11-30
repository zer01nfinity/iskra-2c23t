<!-- Firmware update: choose an image (checked by the backend), confirm, then
     the flasher's stages with a progress bar while writing, and the result.
     The meter enters its bootloader by itself when it can; the raw write
     asks for administrator rights. Never copies the file to the drive. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import { FolderOpen, Zap, CircleCheck, CircleX } from "lucide-vue-next";
import { connected, store } from "../../store";
import { fill, t } from "../../i18n";
import Panel from "../../components/Panel.vue";
import FlashConfirm from "./FlashConfirm.vue";
import { sys, system, type FwStage } from "./backend";

const fw = computed(() => sys.status?.firmware ?? { picked: null, job: null });
const job = computed(() => fw.value.job);
const busy = computed(() => !!job.value?.busy);
const confirm = ref(false);

const info = computed(() => {
  const p = fw.value.picked;
  if (!p) return "";
  return `${p.version || "—"} · ${p.hw} · base 0x${p.base.toString(16).toUpperCase()} · ${Math.floor(p.size / 1024)} KB`;
});
const selfBoot = computed(() => connected() && !store.state?.demo && !!store.state?.caps.bootloader);

function stageText(s: FwStage): string {
  switch (s.kind) {
    case "checking": return t("Перевіряю образ…", "Checking the firmware image…");
    case "waitingBootloader": return fill(t(
      "Чекаю на завантажувач приладу (залишилось %d с). Якщо нічого не відбувається: вимкніть прилад, затисніть MENU і натисніть живлення.",
      "Waiting for the meter's bootloader (%d s left). If nothing happens: power off, hold MENU and press Power."), s.remainingS ?? 0);
    case "found": return fill(t("Знайдено диск завантажувача: %@ (%d байт).", "Bootloader volume found: %@ (%d bytes)."), s.device ?? "", s.size ?? 0);
    case "authorizing": return t("Чекаю на дозвіл адміністратора…", "Waiting for administrator approval…");
    case "writing": return fill(t("Запис прошивки: %d з %d секторів…", "Writing firmware: %d of %d sectors…"), s.done ?? 0, s.total ?? 0);
    case "waitingMeter": return t("Записано. Чекаю, поки прилад перезапуститься…", "Written. Waiting for the meter to restart…");
    case "finished": return t("Готово.", "Done.");
  }
}
const note = computed(() => {
  const n = job.value?.note;
  if (!n) return null;
  return n === "restarting" ? t("Прилад перезапускається в режим оновлення…", "The meter restarts into update mode…") : n;
});
const progress = computed(() => {
  const s = job.value?.stage;
  if (s?.kind !== "writing" || !s.total) return null;
  return (s.done ?? 0) / s.total;
});
const STAGES: FwStage["kind"][] = ["checking", "waitingBootloader", "found", "authorizing", "writing", "waitingMeter", "finished"];
const stageIndex = computed(() => (job.value?.stage ? STAGES.indexOf(job.value.stage.kind) : -1));
const canCancel = computed(() => busy.value && stageIndex.value <= 1);

function go() {
  confirm.value = false;
  system({ op: "fwFlash" });
}
</script>

<template>
  <Panel :title="t('Оновлення прошивки', 'Firmware update')">
    <div class="caption">
      {{ t("Вибір образу з перевіркою (вектор скидання, стек, адреса, версія). Прилад сам перейде в режим оновлення, система попросить пароль адміністратора.",
           "Pick an image (reset vector, stack, base and version are checked). The meter enters update mode by itself; the system asks for an administrator password.") }}
    </div>
    <div class="row">
      <button class="btn" :disabled="busy" @click="system({ op: 'fwPick' })">
        <FolderOpen :size="12" />
        {{ t("Вибрати образ…", "Choose image…") }}
      </button>
      <span v-if="fw.picked" class="file" :title="fw.picked.path">{{ fw.picked.file }}</span>
    </div>
    <Transition name="grow">
      <div v-if="fw.picked" class="picked">
        <div class="info mono">{{ info }}</div>
        <button class="btn flash" :disabled="busy" @click="confirm = true">
          <Zap :size="12" fill="currentColor" />
          {{ t("Прошити", "Flash") }}
        </button>
      </div>
    </Transition>

    <Transition name="grow">
      <div v-if="job" class="job">
        <div v-if="job.busy" class="steps">
          <span v-for="(k, i) in STAGES.slice(0, 6)" :key="k" class="step" :class="{ done: i < stageIndex, now: i === stageIndex }" />
        </div>
        <div v-if="note" class="note">{{ note }}</div>
        <template v-if="job.busy && job.stage">
          <Transition name="grow">
            <div v-if="progress != null" class="bar">
              <div class="fill" :style="{ transform: `scaleX(${progress})` }" />
              <span class="pct mono">{{ Math.round(progress * 100) }}%</span>
            </div>
          </Transition>
          <div class="row stage">
            <span class="spinner" />
            <Transition name="val" mode="out-in">
              <span :key="job.stage.kind">{{ stageText(job.stage) }}</span>
            </Transition>
          </div>
        </template>
        <div v-else-if="job.busy" class="row stage"><span class="spinner" /></div>
        <button v-if="canCancel" class="btn" @click="system({ op: 'fwCancel' })">{{ t("Скасувати", "Cancel") }}</button>
        <div v-if="job.result" class="result" :class="job.result.ok ? 'ok' : 'bad'">
          <component :is="job.result.ok ? CircleCheck : CircleX" :size="16" class="ic" />
          <span>{{ job.result.text }}</span>
          <div class="spacer" />
          <button class="btn small" @click="system({ op: 'fwClose' })">OK</button>
        </div>
      </div>
    </Transition>
  </Panel>
  <Teleport to="body">
    <Transition name="sheet">
      <FlashConfirm
        v-if="confirm && fw.picked"
        :file="fw.picked.file"
        :info="info"
        :self-boot="selfBoot"
        @go="go"
        @close="confirm = false"
      />
    </Transition>
  </Teleport>
</template>

<style scoped>
.file {
  font-size: 11.5px;
  min-width: 0;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}
.picked {
  display: flex;
  flex-direction: column;
  align-items: flex-start;
  gap: 8px;
}
.info {
  font-size: 11.5px;
}
.btn.flash {
  background: var(--orange);
  color: #000;
}
.btn.flash:hover:not(:disabled) {
  filter: brightness(1.08);
  background: var(--orange);
}
.job {
  display: flex;
  flex-direction: column;
  align-items: flex-start;
  gap: 8px;
  padding-top: 10px;
  border-top: 1px solid rgba(255, 255, 255, 0.06);
}
.steps {
  display: flex;
  gap: 4px;
  width: 100%;
}
.step {
  flex: 1;
  height: 3px;
  border-radius: 2px;
  background: rgba(255, 255, 255, 0.1);
  transition: background 0.4s var(--ease);
}
.step.done {
  background: var(--orange);
}
.step.now {
  background: linear-gradient(90deg, var(--orange), rgba(255, 122, 69, 0.25), var(--orange));
  background-size: 200% 100%;
  animation: flow 1.2s linear infinite;
}
@keyframes flow {
  to {
    background-position: -200% 0;
  }
}
.note {
  font-size: 12.5px;
}
.bar {
  position: relative;
  width: 100%;
  height: 16px;
  border-radius: 8px;
  background: rgba(255, 255, 255, 0.07);
  overflow: hidden;
}
.fill {
  position: absolute;
  inset: 0;
  transform-origin: left;
  background: linear-gradient(90deg, #ff9d6e, var(--orange));
  transition: transform 0.3s var(--ease);
}
.pct {
  position: absolute;
  inset: 0;
  display: grid;
  place-items: center;
  font-size: 10.5px;
  font-weight: 700;
  color: #fff;
  text-shadow: 0 1px 2px rgba(0, 0, 0, 0.5);
}
.stage {
  font-size: 12.5px;
  align-items: flex-start;
}
.spinner {
  flex: none;
  width: 13px;
  height: 13px;
  margin-top: 1px;
  border-radius: 50%;
  border: 2px solid rgba(255, 255, 255, 0.15);
  border-top-color: var(--orange);
  animation: spin 0.8s linear infinite;
}
@keyframes spin {
  to {
    transform: rotate(360deg);
  }
}
.result {
  display: flex;
  align-items: flex-start;
  gap: 8px;
  width: 100%;
  font-size: 12.5px;
  padding: 8px 10px;
  border-radius: 8px;
}
.result .ic {
  flex: none;
  margin-top: 1px;
}
.result.ok {
  color: var(--green);
  background: color-mix(in srgb, var(--green) 10%, transparent);
}
.result.bad {
  color: var(--red);
  background: color-mix(in srgb, var(--red) 10%, transparent);
}
.result .btn {
  color: var(--text);
}
.grow-enter-active,
.grow-leave-active {
  transition: opacity 0.25s var(--ease), transform 0.25s var(--ease);
}
.grow-enter-from,
.grow-leave-to {
  opacity: 0;
  transform: translateY(-4px);
}
.val-enter-active,
.val-leave-active {
  transition: opacity 0.15s var(--ease);
}
.val-enter-from,
.val-leave-to {
  opacity: 0;
}
.sheet-enter-active,
.sheet-leave-active {
  transition: opacity 0.22s var(--ease);
}
.sheet-enter-active :deep(.sheet),
.sheet-leave-active :deep(.sheet) {
  transition: transform 0.26s var(--ease), opacity 0.22s var(--ease);
}
.sheet-enter-from,
.sheet-leave-to {
  opacity: 0;
}
.sheet-enter-from :deep(.sheet),
.sheet-leave-to :deep(.sheet) {
  transform: translateY(12px) scale(0.97);
}
</style>
