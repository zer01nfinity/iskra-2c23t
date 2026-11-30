<!-- One meter key: click = short press; on keys with a long press, holding it
     0.7 s fills a bar and sends the long press on release. `lit` flashes the
     key when it was pressed from the keyboard. -->
<script setup lang="ts">
import { computed, onUnmounted, ref } from "vue";
import { t } from "../../i18n";
import { LONG_KEYS, LONG_MS } from "./keys";

const props = defineProps<{ name: string; label?: string; disabled?: boolean; lit?: boolean }>();
const emit = defineEmits<{ press: [name: string, long: boolean] }>();

const hasLong = computed(() => LONG_KEYS.includes(props.name));
const down = ref(false);
const long = ref(false);
let at = 0;
let timer = 0;

function start(e: PointerEvent) {
  if (props.disabled || e.button !== 0) return;
  (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
  down.value = true;
  long.value = false;
  at = performance.now();
  if (hasLong.value) timer = window.setTimeout(() => (long.value = true), LONG_MS);
}
function end() {
  if (!down.value) return;
  clearTimeout(timer);
  const held = performance.now() - at;
  down.value = false;
  long.value = false;
  emit("press", props.name, hasLong.value && held >= LONG_MS);
}
function cancel() {
  clearTimeout(timer);
  down.value = false;
  long.value = false;
}
onUnmounted(() => clearTimeout(timer));
</script>

<template>
  <button
    class="key mono"
    :class="{ down: down || lit, long, haslong: hasLong }"
    :disabled="disabled"
    :title="hasLong ? t('Утримуйте для довгого натискання', 'Hold for a long press') : name"
    @pointerdown="start"
    @pointerup="end"
    @pointercancel="cancel"
    @keydown.prevent
  >
    <span class="label">{{ label ?? name }}</span>
    <span v-if="hasLong" class="hold" :class="{ run: down }" />
  </button>
</template>

<style scoped>
.key {
  position: relative;
  appearance: none;
  height: 34px;
  min-width: 0;
  border-radius: 8px;
  border: 1px solid rgba(255, 255, 255, 0.1);
  background: rgba(255, 255, 255, 0.07);
  color: var(--text);
  font-size: 13px;
  font-weight: 650;
  cursor: pointer;
  overflow: hidden;
  touch-action: none;
  transition: background 0.18s var(--ease), transform 0.12s var(--ease), box-shadow 0.25s var(--ease), border-color 0.18s;
}
.key:hover:not(:disabled):not(.down) {
  background: rgba(255, 255, 255, 0.11);
}
.key.down {
  background: color-mix(in srgb, var(--amber) 60%, transparent);
  border-color: color-mix(in srgb, var(--amber) 70%, transparent);
  transform: scale(0.96);
  box-shadow: 0 0 14px -2px color-mix(in srgb, var(--amber) 70%, transparent);
  transition-duration: 0.06s;
}
.key.long {
  background: var(--amber);
  color: #000;
}
.key:disabled {
  opacity: 0.4;
  cursor: default;
}
.label {
  position: relative;
}
.hold {
  position: absolute;
  left: 0;
  bottom: 0;
  height: 2px;
  width: 100%;
  background: #fff;
  transform: scaleX(0);
  transform-origin: left;
  opacity: 0.85;
}
.hold.run {
  transform: scaleX(1);
  transition: transform 0.7s linear;
}
</style>
