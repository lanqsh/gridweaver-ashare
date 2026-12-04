<script setup>
import {reactive} from 'vue';
import {cents, integer} from './api.js';
import StrategyField from './StrategyField.vue';
const emit = defineEmits(['save']);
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
  lower: ['Lower bound', 'Lowest allowed buy price.'],
  upper: ['Upper bound', 'Highest allowed sell price.'],
  step: ['Grid spacing', 'Price difference between adjacent levels.'],
  anchor: ['Initial Price', 'Reference price for the first buy levels.'],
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
    throw new Error('Initial Price must lie within the price range.');
  return data;
}
</script>
<template>
  <form class="panel" @submit.prevent="emit('save', payload)">
    <h1>Create strategy</h1>
      <StrategyField id="symbol" name="Stock symbol" hint="Enter a Shanghai or Shenzhen A-share code.">
        <input aria-labelledby="symbol-name"
          v-model.trim="form.symbol"
          required
          placeholder="600000"
        />
      </StrategyField>
      <StrategyField v-for="([name, hint], field) in prices" :key="field" :id="field" :name="`${name} (CNY)`" :hint="hint">
        <input :aria-labelledby="`${field}-name`"
          v-model="form[field]"
          type="number"
          min="0.01"
          step="0.01"
          required
        />
      </StrategyField>
      <StrategyField id="quantity" name="Shares per level" hint="Shares per grid level, in multiples of 100.">
        <input aria-labelledby="quantity-name"
          v-model="form.quantity"
          type="number"
          min="100"
          step="100"
          required
        />
      </StrategyField>
      <StrategyField id="levels" name="Buy levels" hint="Number of buy levels below the reference price (1–100).">
        <input aria-labelledby="levels-name"
          v-model="form.levels"
          type="number"
          min="1"
          max="100"
          required
        />
      </StrategyField>
      <StrategyField id="initial" name="Initial holdings (shares)" hint="Shares you already own when the strategy starts.">
        <input aria-labelledby="initial-name"
          v-model="form.initial"
          type="number"
          min="0"
          required
        />
      </StrategyField>
    <div class="actions">
      <button class="primary">Create strategy</button>
    </div>
  </form>
</template>
