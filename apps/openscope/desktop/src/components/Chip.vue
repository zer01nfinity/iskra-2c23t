<!-- Toggle-like chip used for meter functions and flags. -->
<script setup lang="ts">
defineProps<{ title: string; subtitle?: string; on?: boolean; accent?: string; disabled?: boolean }>();
defineEmits<{ click: [] }>();
</script>

<template>
  <button
    class="chip"
    :class="{ on, sub: !!subtitle }"
    :disabled="disabled"
    :style="accent ? { '--accent': accent } : undefined"
    @click="$emit('click')"
  >
    <span class="t">{{ title }}</span>
    <span v-if="subtitle" class="s">{{ subtitle }}</span>
  </button>
</template>

<style scoped>
.chip {
  appearance: none;
  border: 0;
  border-radius: var(--radius-s);
  background: var(--control);
  color: var(--text);
  min-height: 28px;
  padding: 4px 6px;
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: 1px;
  cursor: pointer;
  transition: background 0.18s var(--ease), color 0.18s var(--ease), transform 0.12s var(--ease), box-shadow 0.18s;
  min-width: 0;
}
.chip.sub {
  min-height: 40px;
}
.chip:hover:not(:disabled):not(.on) {
  background: var(--control-hover);
}
.chip:active:not(:disabled) {
  transform: scale(0.96);
}
.chip.on {
  background: var(--accent, var(--amber));
  color: #000;
  box-shadow: 0 2px 10px -4px var(--accent, var(--amber));
}
.chip:disabled {
  opacity: 0.45;
  cursor: default;
}
.t {
  font-weight: 650;
  font-size: 13px;
  white-space: nowrap;
}
.s {
  font-size: 9.5px;
  color: var(--text-2);
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
  max-width: 100%;
}
.on .s {
  color: rgba(0, 0, 0, 0.62);
}
</style>
