<script setup>
import {reactive} from 'vue';
import {cents, integer} from './api.js';
const emit = defineEmits(['save', 'cancel']);
const form = reactive({
  symbol: '',
  lower: '',
  upper: '',
  step: '',
  anchor: '',
  quantity: 100,
  levels: 1,
  initial: 0,
});
const prices = {
  lower: 'Lower bound',
  upper: 'Upper bound',
  step: 'Grid spacing',
  anchor: 'Anchor',
};
function payload() {
  const data = {
    symbol: form.symbol.trim(),
    quantity: integer(form.quantity),
    levels: integer(form.levels),
    initial: integer(form.initial, 0),
  };
  for (const field of Object.keys(prices)) data[field] = cents(form[field]);
  if (data.upper <= data.lower)
    throw new Error('Upper bound must exceed lower bound.');
  if (data.anchor < data.lower || data.anchor > data.upper)
    throw new Error('Anchor must lie within the price range.');
  return data;
}
</script>
<template>
  <form class="panel" @submit.prevent="emit('save', payload)">
    <h1>Create strategy</h1>
    <div class="grid">
      <label
        >Stock symbol<input
          v-model.trim="form.symbol"
          required
          placeholder="600000"
      /></label>
      <label v-for="(name, field) in prices" :key="field"
        >{{ name }} (CNY)<input
          v-model="form[field]"
          type="number"
          min="0.01"
          step="0.01"
          required
      /></label>
      <label
        >Shares per level<input
          v-model="form.quantity"
          type="number"
          min="100"
          step="100"
          required
      /></label>
      <label
        >Buy levels<input
          v-model="form.levels"
          type="number"
          min="1"
          max="100"
          required
      /></label>
      <label
        >Initial holdings (shares)<input
          v-model="form.initial"
          type="number"
          min="0"
          required
      /></label>
    </div>
    <div class="actions">
      <button class="primary">Create strategy</button
      ><button type="button" @click="emit('cancel')">Cancel</button>
    </div>
  </form>
</template>
