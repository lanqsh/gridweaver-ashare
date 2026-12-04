<script setup>
import {reactive} from 'vue';
import {cents, integer, yuan} from './api.js';
import StrategyField from './StrategyField.vue';
const emit = defineEmits(['save', 'cancel']);
const props = defineProps({config: Object});
const form = reactive({
  symbol: '',
  lower: '',
  upper: '',
  step: '',
  quantity: '100',
  levels: '',
  initial: '',
});
const prices = {
  lower: ['Lower bound', 'Lowest allowed buy price.'],
  upper: ['Upper bound', 'Highest allowed sell price.'],
  step: ['Grid spacing', 'Price difference between adjacent levels.'],
};
if (props.config) {
  for (const key of Object.keys(form))
    form[key] = key in prices ? yuan(props.config[key]) : String(props.config[key]);
}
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
  return data;
}
</script>
<template>
  <form class="panel" @submit.prevent="emit('save', payload)">
    <h1>{{ config ? 'Edit strategy parameters' : 'Create strategy' }}</h1>
    <div class="strategy-fields">
      <StrategyField id="symbol" name="Stock symbol" hint="Enter a Shanghai or Shenzhen A-share code.">
        <input aria-labelledby="symbol-name"
          v-model.trim="form.symbol"
          :readonly="!!config"
          required
        />
      </StrategyField>
      <StrategyField v-for="([name, hint], field) in prices" :key="field" :id="field" :name="name" :hint="hint">
        <input :aria-labelledby="`${field}-name`"
          v-model="form[field]"
          inputmode="decimal"
          required
        />
      </StrategyField>
      <StrategyField id="quantity" name="Shares per level" hint="Enter a multiple of 100 shares.">
        <input aria-labelledby="quantity-name"
          v-model="form.quantity"
          inputmode="numeric"
          pattern="0*[1-9][0-9]*00"
          required
        />
      </StrategyField>
      <StrategyField id="levels" name="Grid levels" hint="Levels per side (1–5). Below two groups of holdings, buy one group at market.">
        <input aria-labelledby="levels-name"
          v-model="form.levels"
          inputmode="numeric"
          pattern="0*[1-5]"
          required
        />
      </StrategyField>
      <StrategyField id="initial" name="Initial holdings" hint="Shares you already own when the strategy starts.">
        <input aria-labelledby="initial-name"
          v-model="form.initial"
          inputmode="numeric"
          pattern="[0-9]+"
          required
        />
      </StrategyField>
    </div>
    <div class="actions">
      <button class="primary">{{ config ? 'Save parameters' : 'Create strategy' }}</button>
      <button type="button" @click="emit('cancel')">Cancel</button>
    </div>
  </form>
</template>

<style scoped>
.strategy-fields {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(min(100%, 20rem), 1fr));
  gap: 16px 32px;
  margin-bottom: 20px;
}
</style>
