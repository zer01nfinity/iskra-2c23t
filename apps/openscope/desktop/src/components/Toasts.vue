<!-- Short messages at the bottom of the window. -->
<script setup lang="ts">
import { store } from "../store";
</script>

<template>
  <TransitionGroup name="pop" tag="div" class="toasts">
    <div v-for="m in store.toasts" :key="m.id" class="toast" :class="{ error: m.error }">{{ m.text }}</div>
  </TransitionGroup>
</template>

<style scoped>
.toasts {
  position: fixed;
  left: 0;
  right: 0;
  bottom: 18px;
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 6px;
  pointer-events: none;
  z-index: 100;
}
.toast {
  padding: 8px 16px;
  border-radius: 999px;
  background: rgba(60, 60, 60, 0.92);
  backdrop-filter: blur(12px);
  box-shadow: 0 6px 24px rgba(0, 0, 0, 0.4);
  font-size: 13px;
}
.toast.error {
  background: rgba(230, 60, 60, 0.95);
  color: #fff;
}
</style>
