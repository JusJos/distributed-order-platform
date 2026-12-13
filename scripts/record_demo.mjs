// Records one real run per demo scenario from the running backend (started with -Chaos)
// into frontend/src/recordings.json, which the UI replays when no backend is reachable.
//   node scripts/record_demo.mjs
import { writeFileSync } from 'node:fs';
import { SCENARIOS, STATIONS } from '../frontend/src/story.js';

const ENGINE = 'http://127.0.0.1:8080';
const SVC = { inventory: 8081, payment: 8082, shipping: 8083, notification: 8084 };
const PRODUCTS = ['b1000000-0000-0000-0000-000000000001', 'b2000000-0000-0000-0000-000000000002', 'b3000000-0000-0000-0000-000000000003'];
const ORDER = { customer_id: 'c0000000-0000-0000-0000-000000000001', amount: 398,
  items: [{ product_id: PRODUCTS[1], quantity: 1 }] };
const TERMINAL = ['COMPLETED', 'COMPENSATED', 'FAILED'];

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const get = async (url) => (await fetch(url)).json();
const post = (url, body, headers = {}) =>
  fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json', ...headers }, body: JSON.stringify(body) });
const setChaos = (cfg) => Promise.all(STATIONS.map(({ svc }) =>
  post(`http://127.0.0.1:${SVC[svc]}/chaos`, { fail_rate: 0, reject_rate: 0, latency_ms: 0, fail_next: 0, ...(cfg[svc] || {}) })));

const stock = {};
for (const id of PRODUCTS) stock[id] = (await get(`http://127.0.0.1:${SVC.inventory}/inventory/stock/${id}`)).available;

const runs = {};
for (const sc of SCENARIOS) {
  await setChaos(sc.chaos);
  const res = await post(`${ENGINE}/api/v1/orders`, ORDER, { 'Idempotency-Key': crypto.randomUUID() });
  const { saga_id } = await res.json();
  let saga;
  for (let i = 0; i < 600; i++) {
    await sleep(250);
    saga = await get(`${ENGINE}/api/v1/orders/${saga_id}`);
    if (TERMINAL.includes(saga.status)) break;
    // "Payment down": once the refund is parked, bring payment back so the run finishes.
    if (saga.status === 'COMPENSATING' && saga.compensation_rounds >= 1) await setChaos({});
  }
  const events = await get(`${ENGINE}/api/v1/events/${saga_id}`);
  runs[sc.id] = { saga, events };
  console.log(`${sc.id.padEnd(9)} ${saga.status.padEnd(12)} ${events.length} events`);
}
await setChaos({});

const out = new URL('../frontend/src/recordings.json', import.meta.url);
writeFileSync(out, JSON.stringify({ recorded_at: new Date().toISOString(), stock, runs }, null, 1));
console.log('wrote', out.pathname);
