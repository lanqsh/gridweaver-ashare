<script setup>
import {ref, computed, onMounted, onUnmounted} from 'vue';
import {api, yuan} from './api.js';
import StrategyForm from './StrategyForm.vue';
import StrategyDetail from './StrategyDetail.vue';
import FillConfirmation from './FillConfirmation.vue';
import Users from './Users.vue';

const user = ref(null),
  strategies = ref([]),
  users = ref([]),
  page = ref('list'),
  selected = ref(null);
const loading = ref(true),
  busy = ref(false),
  error = ref(''),
  notice = ref('');
const username = ref(''),
  password = ref(''),
  bark = ref('');
const strategy = computed(() =>
  strategies.value.find((s) => s.id === selected.value),
);
const pending = computed(() => {
  for (const s of strategies.value) {
    const fill = s.trades.find((t) => t.status === 'simulated');
    if (fill) return {strategy: s, fill};
  }
  return null;
});
let refreshSequence = 0;
let polling = false;
let timer;
const pollError = ref('');
function open(next, id = null) {
  page.value = next;
  selected.value = id;
  error.value = '';
  notice.value = '';
  bark.value = next === 'settings' ? user.value.bark_key : '';
}
function clearSession() {
  ++refreshSequence;
  pollError.value = '';
  user.value = null;
  strategies.value = [];
  users.value = [];
  password.value = '';
  open('list');
}
async function run(action) {
  if (busy.value) return;
  busy.value = true;
  error.value = '';
  notice.value = '';
  try {
    await action();
  } catch (e) {
    if (e.status === 401 && user.value) clearSession();
    error.value = e.message;
  } finally {
    busy.value = false;
  }
}
async function refresh() {
  const sequence = ++refreshSequence;
  const result = await api('strategies');
  if (sequence === refreshSequence) {
    strategies.value = result;
    pollError.value = '';
  }
}
async function poll() {
  if (!user.value || busy.value || polling) return;
  const session = user.value;
  polling = true;
  try {
    await refresh();
  } catch (e) {
    if (user.value === session && !busy.value) {
      if (e.status === 401) clearSession();
      else pollError.value = e.message;
    }
  } finally {
    polling = false;
  }
}
onMounted(() => {
  timer = window.setInterval(poll, 15000);
  window.addEventListener('focus', poll);
});
onUnmounted(() => {
  window.clearInterval(timer);
  window.removeEventListener('focus', poll);
});
function resolveFill(id, makePayload) {
  run(async () => {
    ++refreshSequence;
    try {
      const updated = await api(`strategies/${id}/trades`, 'POST', makePayload());
      strategies.value = strategies.value.map((s) => s.id === id ? updated : s);
    } catch (e) {
      if (e.status === 409 || e.status === 404) await refresh();
      throw e;
    }
  });
}
async function loadUsers() {
  users.value = await api('users');
}
onMounted(() =>
  run(async () => {
    try {
      try {
        user.value = await api('me');
      } catch (e) {
        if (e.status !== 401) throw e;
      }
      if (user.value) await refresh();
    } finally {
      loading.value = false;
    }
  }),
);
function login() {
  run(async () => {
    await api('login', 'POST', {
      username: username.value.trim(),
      password: password.value,
    });
    password.value = '';
    user.value = await api('me');
    open('list');
    await refresh();
  });
}
function saveBark() {
  run(async () => {
    try {
      await api('bark', 'POST', {key: bark.value.trim()});
    } catch (e) {
      if (e.status === 502) user.value = await api('me');
      throw e;
    }
    user.value = await api('me');
    bark.value = user.value.bark_key;
    notice.value = bark.value ? 'Settings saved. Bark accepted the confirmation notification.' : 'Notifications disabled.';
  });
}
function create(makePayload) {
  run(async () => {
    await api('strategies', 'POST', makePayload());
    open('list');
    notice.value = 'Strategy created.';
    await refresh();
  });
}
function updateConfig(makePayload) {
  run(async () => {
    const id = selected.value;
    ++refreshSequence;
    const updated = await api(`strategies/${id}/config`, 'POST', makePayload());
    strategies.value = strategies.value.map((s) => s.id === id ? updated : s);
    open('detail', id);
    notice.value = 'Strategy parameters saved.';
  });
}
function trade(makePayload, saved) {
  run(async () => {
    await api(`strategies/${selected.value}/trades`, 'POST', makePayload());
    saved();
    notice.value = 'Trade saved.';
    await refresh();
  });
}
function manage(path, method, data, saved) {
  run(async () => {
    await api(path, method, data);
    saved();
    notice.value = 'User updated.';
    await loadUsers();
  });
}
function deleteStrategy() {
  if (!confirm('Delete this strategy? This action cannot be undone.')) return;
  run(async () => {
    const id = selected.value;
    await api(`strategies/${id}`, 'DELETE');
    strategies.value = strategies.value.filter((s) => s.id !== id);
    open('list');
    notice.value = 'Strategy deleted.';
  });
}
</script>

<template>
  <header>
    <div class="bar">
      <strong><i aria-hidden="true">▦</i> GridWeaver</strong
      ><span>A-share grid</span
      ><button
        v-if="user"
        class="quiet end"
        :disabled="busy"
        @click="
          run(async () => {
            await api('logout', 'POST', {});
            clearSession();
          })
        "
      >
        Sign out · {{ user.username }}
      </button>
    </div>
  </header>
  <main :aria-busy="busy">
    <nav v-if="user">
      <button
        :class="{active: ['list', 'detail', 'create', 'edit'].includes(page)}"
        :disabled="busy"
        @click="open('list')"
      >
        Strategies</button
      ><button
        :class="{active: page === 'settings'}"
        :disabled="busy"
        @click="open('settings')"
      >
        Notification settings</button
      ><button
        v-if="user.admin"
        :class="{active: page === 'users'}"
        :disabled="busy"
        @click="
          run(async () => {
            open('users');
            await loadUsers();
          })
        "
      >
        User management
      </button>
    </nav>
    <p v-if="error" role="alert" class="error">{{ error }}</p>
    <p v-if="pollError" role="alert" class="error">{{ pollError }}</p>
    <p v-if="notice" role="status" class="notice">{{ notice }}</p>
    <p v-if="loading">Loading...</p>
    <fieldset v-else :disabled="busy">
      <form v-if="!user" class="panel narrow" @submit.prevent="login">
        <h1>Sign in</h1>
        <label
          >Username<input
            v-model.trim="username"
            autocomplete="username"
            required /></label
        ><label
          >Password<input
            v-model="password"
            type="password"
            autocomplete="current-password"
            required /></label
        ><button class="primary">Sign in</button>
      </form>
      <template v-else-if="page === 'list'">
        <div class="heading">
          <h1>My strategies</h1>
          <button class="end" @click="run(refresh)">Refresh</button
          ><button class="primary" @click="open('create')">
            Create strategy
          </button>
        </div>
        <p v-if="!strategies.length && !error" class="panel">
          Create a strategy to see quotes and trades here.
        </p>
        <div class="cards">
          <button
            v-for="s in strategies"
            :key="s.id"
            class="card"
            @click="open('detail', s.id)"
          >
            <strong>{{ s.config.symbol }}</strong
            ><small>Strategy #{{ s.id }}</small
            ><span>Last price (CNY)</span><b>{{ yuan(s.last_price) }}</b
            ><span
              >Range {{ yuan(s.config.lower) }} –
              {{ yuan(s.config.upper) }}</span
            >
          </button>
        </div>
      </template>
      <StrategyForm
        v-else-if="page === 'create'"
        @cancel="open('list')"
        @save="create"
      />
      <StrategyForm
        v-else-if="page === 'edit' && strategy"
        :config="strategy.config"
        @cancel="open('detail', selected)"
        @save="updateConfig"
      />
      <StrategyDetail
        v-else-if="page === 'detail' && strategy"
        :key="strategy.id"
        :strategy="strategy"
        @back="open('list')"
        @edit-config="open('edit', selected)"
        @save="trade"
        @refresh="run(refresh)"
        @delete="deleteStrategy"
      />
      <form
        v-else-if="page === 'settings'"
        class="panel narrow"
        @submit.prevent="saveBark"
      >
        <h1>Bark notifications</h1>
        <p>
          Notifications are {{ user.bark_enabled ? 'enabled' : 'disabled' }}.
          Save an empty key to turn notifications off.
        </p>
        <label
          >Bark device key<input
            v-model="bark"
            type="text"
            autocomplete="off" /></label
        ><button class="primary">Save settings</button>
      </form>
      <Users
        v-else-if="page === 'users' && user.admin"
        :users="users"
        @manage="manage"
        @refresh="run(loadUsers)"
      />
    </fieldset>
    <FillConfirmation
      v-if="user && pending"
      :key="`${pending.strategy.id}-${pending.fill.id}`"
      :strategy="pending.strategy"
      :fill="pending.fill"
      :busy="busy"
      :error="error || pollError"
      @answer="resolveFill"
    />
  </main>
</template>
