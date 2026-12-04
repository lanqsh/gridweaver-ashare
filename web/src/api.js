export async function api(path, method = 'GET', data) {
  let response;
  try {
    response = await fetch(`/api/${path}`, {
      method,
      credentials: 'same-origin',
      cache: 'no-store',
      headers: data === undefined ? {} : {'Content-Type': 'application/json'},
      body: JSON.stringify(data),
    });
  } catch {
    throw new Error('Connection failed. Check your network and try again.');
  }
  const text = await response.text();
  let value;
  try {
    value = text.trim() ? JSON.parse(text) : null;
  } catch {
    if (response.ok) throw new Error('Invalid server response.');
  }
  if (!response.ok) {
    const error = new Error(
      value?.error || `Request failed (HTTP ${response.status}).`,
    );
    error.status = response.status;
    throw error;
  }
  return value;
}

export function cents(value) {
  const text = String(value).trim();
  if (!/^\d+(\.\d{1,2})?$/.test(text))
    throw new Error('Enter a positive price with at most two decimal places.');
  const [whole, fraction = ''] = text.split('.');
  return integer(whole + fraction.padEnd(2, '0'));
}

export function integer(value, min = 1) {
  const number = Number(value);
  if (!String(value).trim() || !Number.isSafeInteger(number) || number < min) {
    throw new Error(`Enter an integer greater than or equal to ${min}.`);
  }
  return number;
}

export const yuan = (value) => (value == null ? '—' : (value / 100).toFixed(2));

export function uuid() {
  if (crypto.randomUUID) return crypto.randomUUID();
  const bytes = crypto.getRandomValues(new Uint8Array(16));
  bytes[6] = (bytes[6] & 15) | 64;
  bytes[8] = (bytes[8] & 63) | 128;
  const hex = Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join(
    '',
  );
  return [
    hex.slice(0, 8),
    hex.slice(8, 12),
    hex.slice(12, 16),
    hex.slice(16, 20),
    hex.slice(20),
  ].join('-');
}
