<!-- A macOS-style switch. -->
<script setup lang="ts">
defineProps<{ modelValue: boolean; disabled?: boolean; label?: string }>();
defineEmits<{ "update:modelValue": [boolean] }>();
</script>

<template>
  <label class="sw" :class="{ disabled }">
    <span v-if="label" class="label">{{ label }}</span>
    <button
      class="track"
      :class="{ on: modelValue }"
      :disabled="disabled"
      role="switch"
      :aria-checked="modelValue"
      @click="$emit('update:modelValue', !modelValue)"
    >
      <span class="knob" />
    </button>
  </label>
</template>

<style scoped>
.sw {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  cursor: pointer;
}
.sw.disabled {
  opacity: 0.45;
  cursor: default;
}
.track {
  appearance: none;
  border: 0;
  width: 32px;
  height: 18px;
  border-radius: 9px;
  background: #4a4a4a;
  position: relative;
  cursor: inherit;
  padding: 0;
  transition: background 0.2s var(--ease);
}
.track.on {
  background: var(--blue);
}
.knob {
  position: absolute;
  top: 1.5px;
  left: 1.5px;
  width: 15px;
  height: 15px;
  border-radius: 50%;
  background: #f2f2f2;
  box-shadow: 0 1px 2px rgba(0, 0, 0, 0.4);
  transition: transform 0.22s var(--ease);
}
.track.on .knob {
  transform: translateX(14px);
}
.label {
  font-size: 12.5px;
}
</style>
