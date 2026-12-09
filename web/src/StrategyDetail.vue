<script setup>
import {ref, nextTick} from 'vue';
import {cents, integer, uuid, yuan} from './api.js';
const props = defineProps({strategy: Object});
const emit = defineEmits(['save', 'back', 'refresh', 'edit-config', 'delete']);
const form = ref(null),
  editor = ref(null);
const sideName = {buy: 'Buy', sell: 'Sell'},
  statusName = {
    confirmed: 'Confirmed',
    missed: 'Missed',
    simulated: 'Simulated',
    void: 'Voided',
  };
const configName = {
  lower: 'Lower bound (CNY)',
  upper: 'Upper bound (CNY)',
  step: 'Spacing (CNY)',
  quantity: 'Shares per level',
  levels: 'Levels',
  initial: 'Initial holdings',
};
const priceFields = ['lower', 'upper', 'step'];
const sortedOrders = () =>
  [...props.strategy.orders].sort((a, b) => a.price - b.price);
let previousBody, requestId;
async function edit(row, status = 'confirmed', existing = false) {
  previousBody = undefined;
  form.value = {
    id: existing ? row.id : undefined,
    side: row?.side ?? 'buy',
    level: row ? yuan(row.level) : '',
    price: row ? yuan(row.price) : '',
    quantity: row?.quantity ?? props.strategy.config.quantity,
    status,
    time: '',
    priorTime: existing ? row.time : undefined,
  };
  await nextTick();
  editor.value?.focus();
  editor.value?.scrollIntoView({block: 'center'});
}
function payload() {
  const f = form.value;
  const data = {
    id: f.id,
    side: f.side,
    level: cents(f.level),
    price: cents(f.price),
    quantity: integer(f.quantity),
    status: f.status,
  };
  if (f.time) data.time = new Date(f.time).toISOString();
  else if (f.priorTime != null) data.time = f.priorTime;
  const body = JSON.stringify(data);
  if (body !== previousBody) {
    requestId = uuid();
    previousBody = body;
  }
  return {...data, request_id: requestId};
}
</script>
<template>
  <button class="quiet" @click="emit('back')">‹ Strategies</button>
  <div class="heading">
    <h1>
      {{ strategy.config.symbol }} <small>#{{ strategy.id }}</small>
    </h1>
    <button class="end" @click="emit('edit-config')">Edit parameters</button>
    <button @click="emit('refresh')">Refresh</button>
    <button @click="emit('delete')">Delete</button>
  </div>
  <section class="panel">
    <div class="quote">
      <span>Last price (CNY)</span
      ><strong>{{ yuan(strategy.last_price) }}</strong>
    </div>
    <dl class="metrics">
      <div v-for="(name, key) in configName" :key="key">
        <dt>{{ name }}</dt>
        <dd>
          {{
            priceFields.includes(key)
              ? yuan(strategy.config[key])
              : strategy.config[key]
          }}
        </dd>
      </div>
    </dl>
  </section>
  <div class="cards">
    <section
      v-for="(title, key) in {
        confirmed: 'Confirmed holdings',
        estimated: 'Estimated holdings',
        sellable: 'Estimated sellable today',
      }"
      :key="key"
      class="panel"
    >
      <h2>{{ title }}</h2>
      <p>{{ strategy[key] }} shares</p>
    </section>
  </div>
  <section class="panel">
    <div class="heading">
      <h2>Suggested orders</h2>
      <button class="end primary" @click="edit(null)">Add trade</button>
    </div>
    <p v-if="!strategy.orders?.length">No open orders.</p>
    <div v-for="o in sortedOrders()" :key="`${o.side}-${o.level}`" class="row">
      <strong :class="`order-${o.side}`">{{ sideName[o.side] }} {{ yuan(o.price) }} CNY</strong
      ><span>Buy level {{ yuan(o.level) }} · {{ o.quantity }} shares</span
      ><button @click="edit(o)">Record fill</button>
    </div>
  </section>
  <p v-if="strategy.orders.some((o) => o.quantity % 100)">
    Orders include odd lots. Check the quantity your broker accepts.
  </p>
  <form
    v-if="form"
    class="panel editor"
    @submit.prevent="emit('save', payload, () => (form = null))"
  >
    <h2 tabindex="-1" ref="editor">
      {{ form.id == null ? 'Manual trade' : `Edit trade #${form.id}` }}
    </h2>
    <div class="grid">
      <label
        >Side<select v-model="form.side">
          <option value="buy">Buy</option>
          <option value="sell">Sell</option>
        </select></label
      >
      <label
        >Buy level (CNY)<input
          v-model="form.level"
          type="number"
          min="0.01"
          step="0.01"
          required
      /></label>
      <label
        >Fill price (CNY)<input
          v-model="form.price"
          type="number"
          min="0.01"
          step="0.01"
          required
      /></label>
      <label
        >Quantity (shares)<input
          v-model="form.quantity"
          type="number"
          min="1"
          required
      /></label>
      <label
        >Status<select v-model="form.status">
          <option value="confirmed">Confirmed</option>
          <option v-if="form.id" value="missed">Missed</option>
        </select></label
      >
      <label
        >Fill time (optional)<input
          v-model="form.time"
          type="datetime-local"
          step="1"
        /><small v-if="form.priorTime"
          >Previous time {{ form.priorTime }}</small
        ></label
      >
    </div>
    <div class="actions">
      <button class="primary">Save trade</button
      ><button type="button" @click="form = null">Cancel</button>
    </div>
  </form>
  <section class="panel">
    <h2>Trades</h2>
    <p v-if="!strategy.trades?.length">No trades yet.</p>
    <div v-for="t in strategy.trades" :key="t.id" class="row">
      <div>
        <strong>{{ t.kind === 'market' ? 'Market replenishment' : sideName[t.side] }} {{ yuan(t.price) }} CNY</strong
        ><small>{{ t.time }} · #{{ t.id }}</small>
      </div>
      <span>Buy level {{ yuan(t.level) }} · {{ t.quantity }} shares</span
      ><b class="status">{{ statusName[t.status] }}</b>
      <div v-if="t.status !== 'void'" class="actions">
        <button @click="edit(t, 'confirmed', true)">
          {{ t.status === 'simulated' ? 'Confirm or edit' : 'Edit' }}</button
        ><button v-if="t.status !== 'missed'" @click="edit(t, 'missed', true)">
          Mark missed
        </button>
      </div>
    </div>
  </section>
</template>
