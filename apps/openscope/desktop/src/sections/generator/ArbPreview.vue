<!-- The ARB waveform as it goes to the meter: bytes 0..255, no axes, a violet
     line over a soft fill; the shape morphs when the file or the point count
     changes. -->
<script setup lang="ts">
import { computed } from "vue";

const props = defineProps<{ bytes: number[]; empty: string }>();
const W = 600;
const H = 110;
const path = computed(() => {
  const b = props.bytes;
  if (b.length < 2) return "";
  // at most ~2 points per unit of width
  const stride = Math.max(1, Math.floor(b.length / (W * 2)));
  let d = "";
  for (let i = 0; i < b.length; i += stride) {
    const x = (i / (b.length - 1)) * W;
    const y = 3 + (1 - b[i] / 255) * (H - 6);
    d += `${i === 0 ? "M" : "L"}${x.toFixed(1)},${y.toFixed(1)}`;
  }
  return d;
});
const area = computed(() => (path.value ? `${path.value}L${W},${H}L0,${H}Z` : ""));
</script>

<template>
  <div class="arb">
    <Transition name="fade" mode="out-in">
      <svg v-if="path" :key="bytes.length" :viewBox="`0 0 ${W} ${H}`" preserveAspectRatio="none">
        <defs>
          <linearGradient id="arb-fill" x1="0" y1="0" x2="0" y2="1">
            <stop offset="0" stop-color="var(--violet)" stop-opacity="0.28" />
            <stop offset="1" stop-color="var(--violet)" stop-opacity="0" />
          </linearGradient>
        </defs>
        <line v-for="y in [0.25, 0.5, 0.75]" :key="y" x1="0" :x2="W" :y1="y * H" :y2="y * H" class="grid" />
        <path :d="area" fill="url(#arb-fill)" />
        <path :d="path" class="line" />
      </svg>
      <div v-else class="empty">{{ empty }}</div>
    </Transition>
  </div>
</template>

<style scoped>
.arb {
  position: relative;
  height: 110px;
  flex: 1;
  min-width: 0;
}
svg {
  width: 100%;
  height: 100%;
  overflow: visible;
}
.grid {
  stroke: rgba(255, 255, 255, 0.06);
  stroke-dasharray: 2 3;
  vector-effect: non-scaling-stroke;
}
.line {
  fill: none;
  stroke: var(--violet);
  stroke-width: 1.8;
  stroke-linejoin: round;
  vector-effect: non-scaling-stroke;
  transition: d 0.35s var(--ease);
}
.empty {
  height: 100%;
  display: flex;
  align-items: center;
  justify-content: center;
  color: var(--text-2);
  font-size: 14px;
}
</style>
