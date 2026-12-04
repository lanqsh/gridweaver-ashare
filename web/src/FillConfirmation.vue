<script setup>
import {onMounted, ref} from 'vue';
import {cents, integer, uuid, yuan} from './api.js';

const props = defineProps({strategy: Object, fill: Object, busy: Boolean, error: String});
const emit = defineEmits(['answer']);
const dialog = ref(null);
const price = ref(yuan(props.fill.price));
const quantity = ref(props.fill.quantity);
onMounted(() => dialog.value.showModal());

function answer(confirmed) {
  emit('answer', props.strategy.id, () => ({
    id: props.fill.id,
    side: props.fill.side,
    level: props.fill.level,
    price: confirmed ? cents(price.value) : props.fill.price,
    quantity: confirmed ? integer(quantity.value) : props.fill.quantity,
    status: confirmed ? 'confirmed' : 'missed',
    expected_status: 'simulated',
    request_id: uuid(),
  }));
}
</script>

<template>
  <dialog ref="dialog" aria-labelledby="fill-question" @cancel.prevent>
    <h2 id="fill-question">Did this order fill?</h2>
    <p>{{ strategy.config.symbol }} · Strategy #{{ strategy.id }} · {{ fill.time }}</p>
    <p>{{ fill.kind === 'market' ? 'Market replenishment' : fill.side === 'buy' ? 'Buy' : 'Sell' }} {{ fill.quantity }} shares at {{ yuan(fill.price) }} CNY</p>
    <form @submit.prevent="answer(true)">
      <fieldset :disabled="busy">
        <label>Actual fill price (CNY)<input v-model="price" type="number" min="0.01" step="0.01" required /></label>
        <label>Actual shares filled<input v-model="quantity" type="number" min="1" step="1" required /></label>
        <p v-if="error" role="alert" class="error">{{ error }}</p>
        <div class="actions">
          <button class="primary" type="submit">Yes</button>
          <button type="button" @click="answer(false)">No</button>
        </div>
      </fieldset>
    </form>
  </dialog>
</template>

<style scoped>
dialog {
  width: min(28rem, 92vw);
  border: 1px solid #bfcdc4;
  border-radius: 12px;
  color: inherit;
}
dialog::backdrop {
  background: rgb(22 62 53 / 45%);
}
</style>
