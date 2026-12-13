// Backend access. LIVE talks to the real services through the Vite proxy.
// REPLAY (used when no backend is reachable, e.g. the static copy on jusjos.com) plays back
// real runs recorded from this backend by scripts/record_demo.mjs.
import RECORDINGS from './recordings.json';

const getJson = async (url) => { const r = await fetch(url); if (!r.ok) throw new Error(r.status); return r.json(); };
const postJson = (url, body, headers = {}) =>
  fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json', ...headers }, body: JSON.stringify(body) });

export async function detectLive() {
  try { const r = await fetch('/health'); return r.ok && (r.headers.get('content-type') || '').includes('json'); }
  catch { return false; }
}

export function liveApi(services) {
  return {
    live: true,
    health: async () => {
      const h = {};
      await Promise.all([['engine', '/health'], ...services.map((s) => [s, `/svc/${s}/health`])].map(async ([k, url]) => {
        try { h[k] = (await fetch(url)).ok; } catch { h[k] = false; }
      }));
      return h;
    },
    chaosAvailable: () => getJson('/svc/payment/chaos').then(() => true, () => false),
    stock: (id) => getJson(`/svc/inventory/inventory/stock/${id}`).then((j) => j.available),
    setChaos: (cfg) => Promise.all(services.map((s) =>
      postJson(`/svc/${s}/chaos`, { fail_rate: 0, reject_rate: 0, latency_ms: 0, fail_next: 0, ...(cfg[s] || {}) }))),
    placeOrder: async (body) => {
      const res = await postJson('/api/v1/orders', body, { 'Idempotency-Key': crypto.randomUUID() });
      const j = await res.json();
      if (!res.ok) throw new Error(j.error || `HTTP ${res.status}`);
      return j;
    },
    poll: async (id) => {
      const [saga, events] = await Promise.all([getJson(`/api/v1/orders/${id}`), getJson(`/api/v1/events/${id}`)]);
      return { saga, events };
    },
  };
}

export function replayApi(services) {
  const stock = { ...RECORDINGS.stock };
  const runs = {};
  let paymentDown = false;
  return {
    live: false,
    health: async () => Object.fromEntries(['engine', ...services].map((k) => [k, true])),
    chaosAvailable: async () => true,
    stock: async (id) => stock[id],
    setChaos: async (cfg) => { paymentDown = !!cfg.payment?.fail_rate; },
    placeOrder: async (body, scenarioId) => {
      const item = body.items[0];
      const id = item.quantity > (stock[item.product_id] ?? 0) ? 'no_stock' : scenarioId;
      const rec = RECORDINGS.runs[id];
      const saga_id = crypto.randomUUID();
      runs[saga_id] = { rec, item };
      return { saga_id, status: 'STARTED' };
    },
    poll: async (saga_id) => {
      const { rec, item } = runs[saga_id];
      // A parked run waits at its first deferral until payment is "brought back".
      const cut = rec.events.findIndex((e) => e.event_type === 'COMPENSATION_DEFERRED');
      const hold = cut >= 0 && paymentDown;
      const events = hold ? rec.events.slice(0, cut + 1) : rec.events;
      const saga = hold ? { ...rec.saga, saga_id, status: 'COMPENSATING', compensation_rounds: 1 } : { ...rec.saga, saga_id };
      if (!hold && saga.status === 'COMPLETED' && !runs[saga_id].counted) {
        runs[saga_id].counted = true;
        stock[item.product_id] -= item.quantity;
      }
      return { saga, events };
    },
  };
}
