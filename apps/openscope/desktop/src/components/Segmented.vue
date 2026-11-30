<!-- A segmented control like macOS's: a rounded track, the selected segment
     lighter, sliding when the choice changes. -->
<script setup lang="ts" generic="T extends string | number | boolean">
import { computed } from "vue";

const props = defineProps<{ options: { value: T; label: string }[]; modelValue: T; small?: boolean }>();
const emit = defineEmits<{ "update:modelValue": [T] }>();
const index = computed(() => Math.max(0, props.options.findIndex((o) => o.value === props.modelValue)));
</script>

<template>
  <div class="seg" :class="{ small }" :style="{ '--n': options.length, '--i': index }">
    <div class="knob" />
    <button
      v-for="o in options"
      :key="String(o.value)"
      :class="{ on: o.value === modelValue }"
      @click="emit('update:modelValue', o.value)"
    >
      {{ o.label }}
    </button>
  </div>
</template>

<style scoped>
.seg {
  position: relative;
  display: grid;
  grid-template-columns: repeat(var(--n), 1fr);
  background: var(--control);
  border-radius: 7px;
  padding: 2px;
  min-height: 24px;
}
.seg.small {
  min-height: 22px;
}
.knob {
  position: absolute;
  top: 2px;
  bottom: 2px;
  left: 2px;
  width: calc((100% - 4px) / var(--n));
  transform: translateX(calc(100% * var(--i)));
  background: var(--control-active);
  border-radius: 5px;
  box-shadow: 0 1px 3px rgba(0, 0, 0, 0.35);
  transition: transform 0.25s var(--ease);
}
button {
  position: relative;
  appearance: none;
  border: 0;
  background: none;
  color: var(--text);
  font-size: 12.5px;
  padding: 2px 10px;
  cursor: pointer;
  white-space: nowrap;
  transition: font-weight 0.1s;
}
button.on {
  font-weight: 650;
}
</style>
