<!-- A macOS-style stepper: the value as text, small up / down arrows. -->
<script setup lang="ts">
import { ChevronDown, ChevronUp } from "lucide-vue-next";

const props = defineProps<{ modelValue: number; min: number; max: number; step?: number; disabled?: boolean }>();
const emit = defineEmits<{ "update:modelValue": [number] }>();

function bump(dir: number) {
  const v = props.modelValue + dir * (props.step ?? 1);
  emit("update:modelValue", Math.min(props.max, Math.max(props.min, v)));
}
</script>

<template>
  <span class="stepper" :class="{ disabled }">
    <button :disabled="disabled || modelValue >= max" @click="bump(1)"><ChevronUp :size="10" :stroke-width="2.6" /></button>
    <button :disabled="disabled || modelValue <= min" @click="bump(-1)"><ChevronDown :size="10" :stroke-width="2.6" /></button>
  </span>
</template>

<style scoped>
.stepper {
  display: inline-flex;
  flex-direction: column;
  background: var(--control);
  border-radius: 6px;
  overflow: hidden;
  box-shadow: 0 1px 2px rgba(0, 0, 0, 0.3);
}
button {
  appearance: none;
  border: 0;
  background: none;
  color: var(--text);
  width: 16px;
  height: 11px;
  padding: 0;
  display: grid;
  place-items: center;
  cursor: pointer;
  transition: background 0.12s;
}
button:hover:not(:disabled) {
  background: var(--control-hover);
}
button:active:not(:disabled) {
  background: var(--control-active);
}
button:disabled {
  opacity: 0.35;
  cursor: default;
}
</style>
