<!-- Rounded panel with an optional title in small caps and something on the right of it. -->
<script setup lang="ts">
defineProps<{ title?: string; accent?: string; bar?: boolean }>();
</script>

<template>
  <section class="panel" :class="{ bar }" :style="accent ? { '--accent': accent } : undefined">
    <header v-if="title || $slots.trailing" class="head">
      <h3 v-if="title">{{ title }}</h3>
      <div class="spacer" />
      <slot name="trailing" />
    </header>
    <slot />
  </section>
</template>

<style scoped>
.panel {
  position: relative;
  background: var(--panel);
  border: 1px solid var(--panel-line);
  border-radius: var(--radius);
  padding: 14px;
  display: flex;
  flex-direction: column;
  gap: 10px;
  min-width: 0;
}
.panel.bar::before {
  content: "";
  position: absolute;
  left: -1px;
  top: 12px;
  bottom: 12px;
  width: 4px;
  border-radius: 2px;
  background: var(--accent, var(--amber));
}
.head {
  display: flex;
  align-items: center;
  gap: 8px;
  min-height: 16px;
}
h3 {
  margin: 0;
  font-size: 10.5px;
  font-weight: 700;
  letter-spacing: 0.1em;
  text-transform: uppercase;
  color: var(--text-2);
}
</style>
