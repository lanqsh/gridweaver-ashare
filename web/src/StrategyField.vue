<script setup>
import {ref} from 'vue';
defineProps({id: String, name: String, hint: String});
const open = ref(false);
</script>

<template>
  <div class="strategy-field">
    <button
      :id="`${id}-name`"
      type="button"
      :aria-describedby="open ? `${id}-hint` : undefined"
      @click="open = true"
      @mouseleave="open = false"
      @blur="open = false"
      @keydown.esc="open = false"
    ><span>{{ name }}</span></button>
    <span v-if="open" :id="`${id}-hint`" role="tooltip">{{ hint }}</span>
    <slot />
  </div>
</template>

<style scoped>
.strategy-field {
  position: relative;
  display: grid;
  grid-template-columns: min(40%, 12rem) minmax(0, 1fr);
  align-items: center;
  gap: 12px;
  margin-bottom: 12px;
  font-size: 0.93rem;
}
:slotted(input) {
  width: clamp(min(8rem, 100%), 25%, 100%);
}
button {
  justify-self: start;
  text-align: left;
  padding: 0;
  min-height: 0;
  background: transparent;
  border: 0;
}
button span {
  padding-bottom: 2px;
  background: repeating-linear-gradient(to right, #9caf9f 0 4px, transparent 4px 8px)
    left bottom / 100% 1px no-repeat;
}
[role='tooltip'] {
  position: absolute;
  bottom: 100%;
  left: 0;
  z-index: 1;
  padding: 4px 8px;
  border-radius: 4px;
  background: #163e35;
  color: white;
  font-size: 0.85rem;
  pointer-events: none;
}
</style>
