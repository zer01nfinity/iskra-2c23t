<!-- The run's steps as a table like the Swift one: a header with column
     dividers, striped rounded rows (empty stripes fill the space), status as
     a coloured chip; new rows slide in. -->
<script setup lang="ts">
import { computed } from "vue";
import { t } from "../../i18n";

import type { StepResult } from "./types";

const props = defineProps<{ results: StepResult[]; running: boolean; minRows?: number }>();
const fillers = computed(() => Math.max(0, (props.minRows ?? 6) - props.results.length - (props.running ? 1 : 0)));
</script>

<template>
  <div class="table">
    <div class="row head">
      <span>#</span>
      <span>{{ t("Крок", "Step") }}</span>
      <span>{{ t("Стан", "Status") }}</span>
      <span>{{ t("Деталі", "Detail") }}</span>
    </div>
    <div class="rows">
      <TransitionGroup name="row">
        <div v-for="(r, i) in results" :key="`${i}:${r.line}`" class="row" :class="{ odd: i % 2 === 0 }">
          <span class="mono num">{{ r.line }}</span>
          <span class="mono src" :title="r.src">{{ r.src }}</span>
          <span><span class="status" :class="r.status">{{ r.status.toUpperCase() }}</span></span>
          <span class="detail" :title="r.detail">{{ r.detail }}</span>
        </div>
        <div v-if="running" key="pending" class="row pending" :class="{ odd: results.length % 2 === 0 }">
          <span />
          <span class="dots"><i /><i /><i /></span>
          <span />
          <span />
        </div>
        <div
          v-for="k in fillers"
          :key="'f' + k"
          class="row filler"
          :class="{ odd: (results.length + (running ? 1 : 0) + k - 1) % 2 === 0 }"
        />
      </TransitionGroup>
    </div>
  </div>
</template>

<style scoped>
.table {
  display: flex;
  flex-direction: column;
  min-width: 0;
  background: rgba(0, 0, 0, 0.12);
  border-radius: 8px;
  overflow: hidden;
}
.row {
  display: grid;
  grid-template-columns: 48px minmax(160px, 1.5fr) 92px minmax(120px, 1.2fr);
  align-items: center;
  min-height: 30px;
  padding: 0 10px;
  border-radius: 6px;
  margin: 0 8px;
  transition: background 0.6s var(--ease);
}
.row > span {
  min-width: 0;
  padding: 0 10px;
}
.head {
  margin: 0;
  padding: 0 18px;
  min-height: 34px;
  background: rgba(255, 255, 255, 0.025);
  border-bottom: 1px solid rgba(255, 255, 255, 0.07);
  font-weight: 600;
  font-size: 12.5px;
  color: var(--text);
}
.head > span + span {
  border-left: 1px solid rgba(255, 255, 255, 0.1);
}
.rows {
  position: relative;
  padding: 6px 0 8px;
  display: flex;
  flex-direction: column;
}
.row.odd {
  background: rgba(255, 255, 255, 0.045);
}
.num {
  color: var(--text-2);
  font-size: 12px;
  text-align: right;
}
.src {
  font-size: 12.5px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
.detail {
  color: var(--text-2);
  font-size: 12.5px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
  font-variant-numeric: tabular-nums;
}
.status {
  display: inline-block;
  font-size: 10.5px;
  font-weight: 750;
  letter-spacing: 0.06em;
  padding: 2px 8px;
  border-radius: 999px;
  color: var(--text);
  background: rgba(255, 255, 255, 0.08);
}
.status.pass {
  color: var(--green);
  background: color-mix(in srgb, var(--green) 16%, transparent);
}
.status.fail,
.status.error {
  color: var(--red);
  background: color-mix(in srgb, var(--red) 17%, transparent);
}
.status.skipped {
  color: var(--text-3);
  background: rgba(255, 255, 255, 0.04);
}
.dots {
  display: inline-flex;
  gap: 4px;
}
.dots i {
  width: 5px;
  height: 5px;
  border-radius: 50%;
  background: var(--accent);
  animation: blink 1s infinite ease-in-out;
}
.dots i:nth-child(2) {
  animation-delay: 0.15s;
}
.dots i:nth-child(3) {
  animation-delay: 0.3s;
}
@keyframes blink {
  0%,
  80%,
  100% {
    opacity: 0.2;
    transform: scale(0.8);
  }
  40% {
    opacity: 1;
    transform: scale(1);
  }
}
.row-enter-active {
  transition: opacity 0.3s var(--ease), transform 0.3s var(--ease), background 0.6s;
}
.row-enter-from {
  opacity: 0;
  transform: translateY(-6px);
}
.row-enter-active:not(.filler):not(.pending) {
  background: color-mix(in srgb, var(--accent) 14%, transparent);
}
.row-leave-active {
  display: none;
}
.row-move {
  transition: transform 0.3s var(--ease);
}
</style>
