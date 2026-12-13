import React, { useEffect, useRef, useState } from 'react';
import confetti from 'canvas-confetti';
import { STATIONS, SCENARIOS, isTerminal, narrate, sameLine, verdict } from './story';
import { Journey } from './components/Journey';

const PRODUCTS = [
  { id: 'b1000000-0000-0000-0000-000000000001', name: 'MacBook Pro 16"', price: 2499.0 },
  { id: 'b2000000-0000-0000-0000-000000000002', name: 'Sony WH-1000XM5', price: 398.0 },
  { id: 'b3000000-0000-0000-0000-000000000003', name: 'Galaxy S24', price: 799.99 },
];
const CUSTOMER = 'c0000000-0000-0000-0000-000000000001';
const REPO = 'https://github.com/JusJos/distributed-order-platform';
const SERVICES = STATIONS.map((s) => s.svc);
const REVEAL_MS = 650; // the real run takes ~50 ms; replay it at reading speed

const usd = (n) => `$${n.toLocaleString('en-US', { minimumFractionDigits: 2 })}`;
const getJson = async (url) => { const r = await fetch(url); if (!r.ok) throw new Error(r.status); return r.json(); };
const postJson = (url, body, headers = {}) =>
  fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json', ...headers }, body: JSON.stringify(body) });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export default function App() {
  const [scenario, setScenario] = useState('normal');
  const [productId, setProductId] = useState(PRODUCTS[1].id);
  const [qty, setQty] = useState(1);
  const [stock, setStock] = useState({});
  const [health, setHealth] = useState({});
  const [chaosOn, setChaosOn] = useState(null);
  const [active, setActive] = useState(null); // { saga, events, amount, product, qty, scenario }
  const [revealed, setRevealed] = useState(0);
  const [orders, setOrders] = useState([]);
  const [tech, setTech] = useState(false);
  const [error, setError] = useState('');
  const [restored, setRestored] = useState(false);
  const running = useRef(false);

  const product = PRODUCTS.find((p) => p.id === productId);
  const pick = SCENARIOS.find((s) => s.id === scenario);

  const refreshStock = () => PRODUCTS.forEach((p) =>
    getJson(`/svc/inventory/inventory/stock/${p.id}`).then((j) => setStock((s) => ({ ...s, [p.id]: j.available }))).catch(() => {}));

  useEffect(() => {
    const check = async () => {
      const h = {};
      await Promise.all([['engine', '/health'], ...SERVICES.map((s) => [s, `/svc/${s}/health`])].map(async ([k, url]) => {
        try { h[k] = (await fetch(url)).ok; } catch { h[k] = false; }
      }));
      setHealth(h);
    };
    check(); refreshStock();
    getJson('/svc/payment/chaos').then(() => setChaosOn(true)).catch(() => setChaosOn(false));
    const t = setInterval(check, 5000);
    return () => clearInterval(t);
  }, []);

  // Reveal one line at a time. Keyed on the event count, not the polled object, so polling
  // doesn't restart the timer. Repeats and hidden events go fast.
  const evCount = active ? active.events.length : 0;
  useEffect(() => {
    if (!active || revealed >= evCount) return;
    const next = narrate(active.events[revealed]);
    const prev = revealed > 0 ? narrate(active.events[revealed - 1]) : null;
    const t = setTimeout(() => setRevealed((n) => n + 1), !next || sameLine(prev, next) ? 150 : REVEAL_MS);
    return () => clearTimeout(t);
  }, [revealed, evCount, active?.saga.saga_id]);

  const storyDone = active && revealed >= active.events.length && isTerminal(active.saga.status);
  useEffect(() => {
    if (!storyDone || active.recorded) return;
    setActive((a) => ({ ...a, recorded: true }));
    setOrders((o) => [{ ...active, recorded: true }, ...o].slice(0, 8));
    refreshStock();
    if (active.saga.status === 'COMPLETED')
      confetti({ particleCount: 70, spread: 60, origin: { x: 0.7, y: 0.6 }, colors: ['#2383e2', '#448361', '#cb912f', '#d44c47'] });
  }, [storyDone]);

  const setChaos = (cfg) => Promise.all(SERVICES.map((s) =>
    postJson(`/svc/${s}/chaos`, { fail_rate: 0, reject_rate: 0, latency_ms: 0, fail_next: 0, ...(cfg[s] || {}) })));

  const placeOrder = async () => {
    if (running.current) return;
    setError('');
    if (scenario !== 'normal' && !chaosOn) { setError('Failure switches are off. Start the backend with -Chaos.'); return; }
    running.current = true;
    try {
      if (chaosOn) await setChaos(pick.chaos);
      const amount = product.price * qty;
      const res = await postJson('/api/v1/orders',
        { customer_id: CUSTOMER, amount, items: [{ product_id: product.id, quantity: qty }] },
        { 'Idempotency-Key': crypto.randomUUID() });
      const first = await res.json();
      if (!res.ok) throw new Error(first.error || `HTTP ${res.status}`);

      setRevealed(0);
      setRestored(false);
      setActive({ amount, product, qty, scenario: pick, recorded: false, saga: first, events: [] });
      const deadline = Date.now() + 10 * 60 * 1000;
      for (;;) {
        await sleep(400);
        const [saga, events] = await Promise.all([
          getJson(`/api/v1/orders/${first.saga_id}`), getJson(`/api/v1/events/${first.saga_id}`)]);
        setActive((a) => ({ ...a, saga, events }));
        if (isTerminal(saga.status) || Date.now() > deadline) break;
      }
    } catch (e) {
      setError(`Order failed to send (${e.message}). Is the backend running?`);
    } finally {
      running.current = false;
    }
  };

  const busy = active && !storyDone;
  const shown = active ? active.events.slice(0, revealed) : [];
  const parked = !!active && active.saga.status === 'COMPENSATING' && (active.saga.compensation_rounds || 0) >= 1
    && shown.some((e) => e.event_type === 'COMPENSATION_DEFERRED');
  const vd = storyDone || parked ? verdict(active.saga, active.events, active.amount) : null;
  const down = Object.values(health).some((x) => x === false);

  return (
    <div className="app">
      <header className="bar">
        <a className="mark" href="https://jusjos.com" target="_top" title="jusjos.com">JJ</a>
        <div className="ttl"><b>Order Saga</b><span>C++17 · Postgres · 5 services</span></div>
        <div className="health" title="Live service health">
          {[['engine', 'Engine'], ...STATIONS.map((s) => [s.svc, s.name])].map(([k, n]) => (
            <span key={k} className={health[k] === false ? 'off' : health[k] ? 'on' : ''}>{n}</span>
          ))}
        </div>
        <button className={`tgl ${tech ? 'on' : ''}`} onClick={() => setTech((t) => !t)}>Internals</button>
        <a className="real" href={REPO} target="_blank" rel="noreferrer">Code ↗</a>
      </header>

      <section className="hero">
        <h1 className="disp big">Break an order<span className="dot">.</span><br />
          <span className="o">Watch it</span> <span className="rot">undo</span> itself<span className="dot">.</span></h1>
        <p className="sub">Every order needs four systems to agree. When one fails halfway, the rest roll back.</p>
      </section>

      {down && <p className="banner">Backend offline. Run <code>.\run_platform.ps1 -Chaos</code> and refresh.</p>}

      <main className="grid">
        <aside className="ctl">
          <div className="blk">
            <p className="lbl"><i>01</i> Break something</p>
            <div className="chips">
              {SCENARIOS.map((s) => (
                <button key={s.id} className={`chip ${scenario === s.id ? 'on' : ''}`} onClick={() => setScenario(s.id)}
                  disabled={busy || (s.id !== 'normal' && chaosOn === false)}>{s.title}</button>
              ))}
            </div>
            <p className="note">{pick.expect}</p>
          </div>

          <div className="blk">
            <p className="lbl"><i>02</i> Order</p>
            <div className="prods">
              {PRODUCTS.map((p) => (
                <button key={p.id} className={`prod ${productId === p.id ? 'on' : ''}`} onClick={() => setProductId(p.id)} disabled={busy}>
                  <b>{p.name}</b><span>{usd(p.price)}</span><i>{stock[p.id] ?? '–'} left</i>
                </button>
              ))}
            </div>
            <div className="buy">
              <div className="qty">
                <button onClick={() => setQty((q) => Math.max(1, q - 1))} disabled={busy} aria-label="Less">−</button>
                <b>{qty}</b>
                <button onClick={() => setQty((q) => q + 1)} disabled={busy} aria-label="More">+</button>
              </div>
              <button className="go" onClick={placeOrder} disabled={busy}>
                {busy ? 'Running…' : <>Place order <b>{usd(product.price * qty)}</b></>}
              </button>
            </div>
            {error && <p className="err">{error}</p>}
          </div>
        </aside>

        <section className="watch">
          <p className="lbl"><i>03</i> Watch</p>
          {active ? (
            <Journey active={active} shown={shown} verdict={vd} parked={parked} restored={restored} tech={tech}
              onSkip={() => setRevealed(active.events.length)}
              onRestore={() => { setChaos({}); setRestored(true); }} />
          ) : (
            <div className="idle">
              <div className="stations ghost">{STATIONS.map((s, i) => <div key={s.id} className="st"><span className="n">0{i + 1}</span><b>{s.name}</b><span className="s">Waiting</span></div>)}</div>
              <p>Pick what breaks, place an order, watch it play out here.</p>
            </div>
          )}
        </section>
      </main>

      {orders.length > 0 && (
        <section className="hist">
          <p className="lbl">Your orders <span className="g">· click to replay · stock only drops for placed orders</span></p>
          <ul>
            {orders.map((o) => {
              const ov = verdict(o.saga, o.events, o.amount);
              return (
                <li key={o.saga.saga_id} className={ov?.tone} onClick={() => { if (!busy) { setActive(o); setRevealed(o.events.length); } }}>
                  <b>{o.product.name} ×{o.qty}</b>
                  <span>broke: {o.scenario.title.toLowerCase()}</span>
                  <em>{ov?.title}</em>
                </li>
              );
            })}
          </ul>
        </section>
      )}

      <footer className="foot">
        {tech
          ? <>Orchestrated saga · 202 + Idempotency-Key · Postgres SKIP LOCKED leases · per-step checkpoints · idempotent, fenced participants · unknown outcomes compensated. Story replayed from <code>/api/v1/events</code>.</>
          : <>Real orders on a real backend, replayed slowly so you can read them.</>}
        {' '}<a href={REPO} target="_blank" rel="noreferrer">Design notes ↗</a>
      </footer>
    </div>
  );
}
