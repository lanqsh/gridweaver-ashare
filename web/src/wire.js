import sodium from 'libsodium-wrappers'

const pending = new WeakMap()
const variant = () => sodium.base64_variants.ORIGINAL
let serverKeyPromise
const storageKey = 'gridweaver.ashare.wire.publicKey.v1'

async function fetchServerKey(timeout) {
  const bootstrap = await fetch('/api/wire/key', {
    mode: 'same-origin', redirect: 'error', cache: 'no-store', credentials: 'omit',
    signal: AbortSignal.timeout(timeout || 10000),
  })
  if (!bootstrap.ok) throw new Error('Secure API key unavailable')
  const { publicKey } = await bootstrap.json()
  const key = sodium.from_base64(publicKey, variant())
  if (key.length !== sodium.crypto_kx_PUBLICKEYBYTES) throw new Error('Invalid secure API key')
  localStorage.setItem(storageKey, publicKey)
  return key
}

async function loadServerKey(timeout) {
  const saved = localStorage.getItem(storageKey)
  return saved ? sodium.from_base64(saved, variant()) : fetchServerKey(timeout)
}

function clearKey(entry) {
  if (entry !== serverKeyPromise) return
  localStorage.removeItem(storageKey)
  serverKeyPromise = undefined
}

export async function encryptRequest(config) {
  const { origin, protocol } = window.location
  const target = new URL(config.url.slice(1), `${origin}/api/`)
  if (protocol !== 'https:' || config.baseURL !== '/api' || !config.url.startsWith('/') ||
      target.origin !== origin || !target.pathname.startsWith('/api/') || target.search || target.hash ||
      config.url !== target.pathname.slice(4)) throw new Error('Invalid secure API target')

  await sodium.ready
  const entry = serverKeyPromise ??= loadServerKey(config.timeout)
  const pair = sodium.crypto_kx_keypair()
  let keys
  try {
    try {
      keys = sodium.crypto_kx_client_session_keys(pair.publicKey, pair.privateKey, await entry)
    } catch (error) {
      clearKey(entry)
      throw error
    }
    const binding = `${config.method.toUpperCase()}\n${target.pathname}`
    const query = new URLSearchParams()
    for (const [name, value] of Object.entries(config.params || {})) {
      if (value != null) query.append(name, value)
    }
    const plaintext = JSON.stringify({ token: '',
      query: query.toString(), body: JSON.stringify(config.data) ?? '' })
    const nonce = sodium.randombytes_buf(sodium.crypto_aead_xchacha20poly1305_ietf_NPUBBYTES)
    const ciphertext = sodium.crypto_aead_xchacha20poly1305_ietf_encrypt(
      plaintext, `gw1/request\n${binding}`, null, nonce, keys.sharedTx)
    const packed = new Uint8Array(nonce.length + ciphertext.length)
    packed.set(nonce)
    packed.set(ciphertext, nonce.length)
    const encoded = sodium.to_base64(packed, variant())
    delete config.params
    config.headers.delete('Authorization')
    config.headers.set('X-Wire-Key', sodium.to_base64(pair.publicKey, variant()))
    if (['get', 'delete'].includes(config.method)) {
      config.headers.set('X-Wire-Data', encoded)
      config.data = undefined
    } else {
      config.headers.set('Content-Type', 'text/plain')
      config.data = encoded
    }
    config.responseType = 'text'
    pending.set(config, { binding, key: keys.sharedRx, entry })
    return config
  } finally {
    sodium.memzero(pair.privateKey)
    if (keys) {
      sodium.memzero(keys.sharedTx)
      if (!pending.has(config)) sodium.memzero(keys.sharedRx)
    }
  }
}

export function discardRequest(config) {
  const state = pending.get(config)
  if (state) sodium.memzero(state.key)
  pending.delete(config)
}

export async function decryptResponse(response) {
  const state = pending.get(response.config)
  if (!state) throw new Error('Missing secure API request state')
  let plain
  try {
    const { binding, key } = state
    const packed = sodium.from_base64(response.data, variant())
    const n = sodium.crypto_aead_xchacha20poly1305_ietf_NPUBBYTES
    plain = sodium.crypto_aead_xchacha20poly1305_ietf_decrypt(null, packed.subarray(n),
      `gw1/response\n${binding}\n${response.status}`, packed.subarray(0, n), key)
  } catch {
    if (state.entry === serverKeyPromise) {
      clearKey(state.entry)
      const refresh = serverKeyPromise = loadServerKey(response.config.timeout)
      try {
        await refresh
      } catch (error) {
        clearKey(refresh)
        throw error
      }
    }
    throw new Error('Could not authenticate API response')
  } finally {
    discardRequest(response.config)
  }
  response.data = JSON.parse(sodium.to_string(plain))
  return response
}
