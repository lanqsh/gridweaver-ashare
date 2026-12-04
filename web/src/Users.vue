<script setup>
import {ref} from 'vue';
defineProps({users: Array});
const emit = defineEmits(['manage', 'refresh']);
const username = ref(''),
  password = ref(''),
  admin = ref(false),
  target = ref(null),
  nextPassword = ref('');
function create() {
  emit(
    'manage',
    'users',
    'POST',
    {
      username: username.value.trim(),
      password: password.value,
      admin: admin.value,
    },
    () => {
      username.value = '';
      password.value = '';
      admin.value = false;
    },
  );
}
function reset() {
  emit(
    'manage',
    `users/${target.value.id}/password`,
    'POST',
    {password: nextPassword.value},
    () => {
      target.value = null;
      nextPassword.value = '';
    },
  );
}
function remove(u) {
  if (window.confirm(`Delete user ${u.username}?`))
    emit('manage', `users/${u.id}`, 'DELETE', undefined, () => {
      target.value = null;
      nextPassword.value = '';
    });
}
</script>
<template>
  <div class="heading">
    <h1>User management</h1>
    <button class="end" @click="emit('refresh')">Refresh</button>
  </div>
  <form class="panel" @submit.prevent="create">
    <h2>Create user</h2>
    <div class="grid">
      <label
        >Username<input
          v-model.trim="username"
          required
          autocomplete="off" /></label
      ><label
        >Password<input
          v-model="password"
          type="password"
          required
          autocomplete="new-password"
      /></label>
    </div>
    <label class="check"
      ><input v-model="admin" type="checkbox" />Administrator access</label
    ><button class="primary">Create user</button>
  </form>
  <section class="panel">
    <h2>Users</h2>
    <div v-for="u in users" :key="u.id" class="row">
      <strong>{{ u.username }}</strong
      ><span>{{ u.admin ? 'Administrator' : 'User' }}</span
      ><button
        @click="
          target = u;
          nextPassword = '';
        "
      >
        Change password</button
      ><button @click="remove(u)">Delete</button>
    </div>
  </section>
  <form v-if="target" class="panel narrow" @submit.prevent="reset">
    <h2>Change password for {{ target.username }}</h2>
    <label
      >New password<input
        v-model="nextPassword"
        type="password"
        autocomplete="new-password"
        required
    /></label>
    <div class="actions">
      <button class="primary">Save password</button
      ><button
        type="button"
        @click="
          target = null;
          nextPassword = '';
        "
      >
        Cancel
      </button>
    </div>
  </form>
</template>
