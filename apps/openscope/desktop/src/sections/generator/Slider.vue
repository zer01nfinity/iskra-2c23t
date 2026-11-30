<!-- A macOS-style slider: with `ticks`, tick marks and a capsule knob (like a
     stepped NSSlider); without, a filled track and a round knob. Emits
     `change` when the user lets go. -->
<script setup lang="ts">
import { computed } from "vue";

const props = defineProps<{ modelValue: number; min: number; max: number; step: number; ticks?: number; disabled?: boolean }>();
const emit = defineEmits<{ "update:modelValue": [number]; change: [number] }>();
const pct = computed(() => Math.min(1, Math.max(0, (props.modelValue - props.min) / (props.max - props.min))));
const input = (e: Event) => emit("update:modelValue", Number((e.target as HTMLInputElement).value));
const change = (e: Event) => emit("change", Number((e.target as HTMLInputElement).value));
</script>

<template>
  <div class="sl" :class="{ disabled, ticked: !!ticks }" :style="{ '--p': pct }">
    <div class="track"><div class="fill" /></div>
    <div v-if="ticks" class="ticks">
      <span v-for="i in ticks + 1" :key="i" />
    </div>
    <div class="knob" />
    <input
      type="range"
      :min="min"
      :max="max"
      :step="step"
      :value="modelValue"
      :disabled="disabled"
      @input="input"
      @change="change"
    />
  </div>
</template>

<style scoped>
.sl {
  --k: 18px;
  position: relative;
  height: 22px;
  min-width: 80px;
  flex: 1;
}
.sl.ticked {
  --k: 9px;
}
.track {
  position: absolute;
  left: 0;
  right: 0;
  top: 50%;
  height: 4px;
  margin-top: -2px;
  border-radius: 2px;
  background: #4d4d4d;
  overflow: hidden;
}
.fill {
  height: 100%;
  width: calc(var(--k) / 2 + (100% - var(--k)) * var(--p));
  background: var(--accent, var(--blue));
  transition: background 0.2s;
}
.ticked .track {
  background: transparent;
}
.ticked .fill {
  display: none;
}
.ticks {
  position: absolute;
  left: calc(var(--k) / 2);
  right: calc(var(--k) / 2);
  top: 50%;
  height: 12px;
  margin-top: -6px;
  display: flex;
  justify-content: space-between;
  pointer-events: none;
}
.ticks span {
  width: 2px;
  border-radius: 1px;
  background: #d8d8d8;
}
.knob {
  position: absolute;
  top: 50%;
  left: calc((100% - var(--k)) * var(--p));
  width: var(--k);
  height: var(--k);
  margin-top: calc(var(--k) / -2);
  border-radius: 50%;
  background: #f4f4f4;
  box-shadow: 0 1px 3px rgba(0, 0, 0, 0.5), 0 0 0 0.5px rgba(0, 0, 0, 0.3);
  pointer-events: none;
  transition: transform 0.15s var(--ease);
}
.ticked .knob {
  height: 22px;
  margin-top: -11px;
  border-radius: 4.5px;
}
input {
  position: absolute;
  inset: 0;
  width: 100%;
  margin: 0;
  opacity: 0;
  cursor: pointer;
}
.sl:active:not(.disabled) .knob {
  transform: scale(1.08);
  background: #fff;
}
.disabled {
  opacity: 0.4;
}
.disabled input {
  cursor: default;
}
</style>
