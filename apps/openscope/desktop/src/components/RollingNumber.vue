<!-- A reading whose digits roll to their new value (like SwiftUI's numericText). -->
<script setup lang="ts">
import { computed } from "vue";

const props = defineProps<{ text: string }>();
const chars = computed(() => [...props.text].map((c, i) => ({ c, key: `${props.text.length}-${i}` })));
const isDigit = (c: string) => c >= "0" && c <= "9";
</script>

<template>
  <span class="roll digits">
    <template v-for="x in chars" :key="x.key">
      <span v-if="isDigit(x.c)" class="slot">
        <span class="strip" :style="{ transform: `translateY(${-Number(x.c) * 10}%)` }">
          <span v-for="d in 10" :key="d">{{ d - 1 }}</span>
        </span>
        <span class="ghost">0</span>
      </span>
      <span v-else class="ch">{{ x.c }}</span>
    </template>
  </span>
</template>

<style scoped>
.roll {
  display: inline-flex;
  line-height: 1;
}
.slot {
  position: relative;
  display: inline-block;
  overflow: hidden;
  height: 1em;
}
.strip {
  position: absolute;
  left: 0;
  top: 0;
  display: flex;
  flex-direction: column;
  transition: transform 0.35s var(--ease);
}
.strip span {
  height: 1em;
}
.ghost {
  visibility: hidden;
}
</style>
