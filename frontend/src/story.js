// Plain-language copy for every engine event. Everything a visitor reads comes from here.

export const STATIONS = [
  { id: 'RESERVE_INVENTORY', svc: 'inventory', name: 'Warehouse',
    doing: 'Reserving the item…', done: 'Reserved.', undoing: 'Restocking…', undone: 'Back on the shelf.', no: 'Out of stock.' },
  { id: 'PROCESS_PAYMENT', svc: 'payment', name: 'Payment',
    doing: 'Charging the card…', done: 'Charged.', undoing: 'Refunding…', undone: 'Refunded.', no: 'Card declined.' },
  { id: 'SCHEDULE_SHIPPING', svc: 'shipping', name: 'Courier',
    doing: 'Booking a pickup…', done: 'Booked.', undoing: 'Cancelling pickup…', undone: 'Pickup cancelled.', no: "Won't take it." },
  { id: 'SEND_NOTIFICATION', svc: 'notification', name: 'Message',
    doing: 'Emailing the customer…', done: 'Sent.', undoing: null, undone: null, no: "Couldn't send." },
];
const byId = Object.fromEntries(STATIONS.map((s) => [s.id, s]));

// What to break for the next order (fault injection on the services).
export const SCENARIOS = [
  { id: 'normal', title: 'Nothing', expect: 'All four steps pass.', chaos: {} },
  { id: 'no_stock', title: 'No stock', expect: 'Warehouse says no. Nobody gets charged.',
    chaos: { inventory: { reject_rate: 1 } } },
  { id: 'declined', title: 'Card declined', expect: 'Payment fails. The item goes back on the shelf.',
    chaos: { payment: { reject_rate: 1 } } },
  { id: 'courier', title: 'Courier refuses', expect: 'Fails after the charge. Refund, then restock.',
    chaos: { shipping: { reject_rate: 1 } } },
  { id: 'glitch', title: 'Payment glitch', expect: 'Payment errors twice. Retries win, order goes through.',
    chaos: { payment: { fail_next: 2 } } },
  { id: 'outage', title: 'Payment down', expect: 'No answer from payment. Roll back to be safe, wait for it, then refund.',
    chaos: { payment: { fail_rate: 1 } } },
];

const TERMINAL = ['COMPLETED', 'COMPENSATED', 'FAILED', 'TIMED_OUT'];
export const isTerminal = (status) => TERMINAL.includes(status);

// One short line per event: { tone: info|good|bad|undo|wait, who, text }
export function narrate(e) {
  const s = byId[e.step_name];
  const p = e.payload || {};
  const at = (tone, text) => s && text && { tone, who: s.name, text };
  const sys = (tone, text) => ({ tone, who: null, text });
  switch (e.event_type) {
    case 'SAGA_STARTED': return sys('info', 'Order received.');
    case 'SAGA_RESUMED': return sys('info', 'Engine restarted. Picked up where it left off.');
    case 'STEP_STARTED': return at('info', s?.doing);
    case 'STEP_COMPLETED': return at('good', s?.done);
    case 'STEP_ATTEMPT_FAILED': return at('bad', `Error ${p.http_status || '(no answer)'}. Retrying.`);
    case 'STEP_FAILED':
      return p.outcome === 'UNKNOWN' ? at('bad', 'Still silent. Did it charge? Unknown, so undo it to be safe.') : at('bad', s?.no);
    case 'COMPENSATION_STARTED':
      return p.failed_step_index === 0 && !p.includes_failed_step
        ? sys('undo', 'Nothing happened yet. Nothing to undo.')
        : sys('undo', 'Rolling back, newest step first.');
    case 'COMPENSATION_STEP_STARTED': return at('undo', s?.undoing);
    case 'COMPENSATION_STEP_COMPLETED': return at('good', s?.undone);
    case 'COMPENSATION_ATTEMPT_FAILED': return at('bad', 'Unreachable. Retrying.');
    case 'COMPENSATION_STEP_FAILED': return at('bad', "Still down. Can't undo yet.");
    case 'COMPENSATION_DEFERRED': return sys('wait', `On hold. Next try in ${p.retry_in_s || '?'}s. Order is saved.`);
    case 'SAGA_COMPLETED': return sys('good', 'Order placed.');
    case 'SAGA_COMPENSATED': return sys('good', 'Order cancelled. Nothing left half-done.');
    case 'SAGA_FAILED': return sys('bad', 'Rollback keeps failing. Flagged for a human.');
    default: return null;
  }
}
export const sameLine = (a, b) => !!a && !!b && a.who === b.who && a.text === b.text;

// waiting | working | retrying | done | refused | unsure | undoing | undone | skipped
export function stationStates(events, finished) {
  const st = Object.fromEntries(STATIONS.map((s) => [s.id, 'waiting']));
  for (const e of events) {
    if (!(e.step_name in st)) continue;
    switch (e.event_type) {
      case 'STEP_STARTED': st[e.step_name] = 'working'; break;
      case 'STEP_ATTEMPT_FAILED': st[e.step_name] = 'retrying'; break;
      case 'STEP_COMPLETED': st[e.step_name] = 'done'; break;
      case 'STEP_FAILED': st[e.step_name] = e.payload?.outcome === 'UNKNOWN' ? 'unsure' : 'refused'; break;
      case 'COMPENSATION_STEP_STARTED':
      case 'COMPENSATION_ATTEMPT_FAILED':
      case 'COMPENSATION_STEP_FAILED': st[e.step_name] = 'undoing'; break;
      case 'COMPENSATION_STEP_COMPLETED': st[e.step_name] = 'undone'; break;
      default: break;
    }
  }
  if (finished) for (const k in st) if (st[k] === 'waiting') st[k] = 'skipped';
  return st;
}

export const STATE_LABEL = {
  waiting: 'Waiting', working: 'Working', retrying: 'Retrying', done: 'Done', refused: 'Said no',
  unsure: 'No answer', undoing: 'Undoing', undone: 'Undone', skipped: 'Skipped',
};

export const fmtMs = (n) => (n < 1000 ? `${n}ms` : `${(n / 1000).toFixed(1)}s`);
export const elapsed = (a, b) => Math.max(0, new Date(b) - new Date(a));

// The result card: { tone, title, why, facts: [{ v, l }] }
export function verdict(saga, events, amount) {
  const money = `$${Number(amount || 0).toLocaleString('en-US', { minimumFractionDigits: 2 })}`;
  const took = events.length > 1 ? fmtMs(elapsed(events[0].created_at, events[events.length - 1].created_at)) : '—';
  const failed = events.find((e) => e.event_type === 'STEP_FAILED');
  const fs = failed && byId[failed.step_name];
  const unknown = failed?.payload?.outcome === 'UNKNOWN';
  const has = (type, step) => events.some((e) => e.event_type === type && e.step_name === step);
  switch (saga.status) {
    case 'COMPLETED':
      return { tone: 'good', title: 'Placed.', why: null,
        facts: [{ v: money, l: 'charged' }, { v: 'Booked', l: 'courier' }, { v: took, l: 'real run' }] };
    case 'COMPENSATED': {
      const charged = has('STEP_COMPLETED', 'PROCESS_PAYMENT') || (unknown && fs?.svc === 'payment');
      return { tone: 'undo', title: 'Cancelled. Nothing lost.',
        why: fs ? `${fs.name}: ${unknown ? 'stopped answering.' : fs.no}` : null,
        facts: [{ v: '$0', l: charged ? 'paid (refunded)' : 'charged' },
          { v: has('STEP_COMPLETED', 'RESERVE_INVENTORY') ? 'Restocked' : 'Untouched', l: 'stock' },
          { v: took, l: 'real run' }] };
    }
    case 'COMPENSATING':
      return { tone: 'wait', title: 'On hold.', why: 'The refund needs payment, and payment is down. The order waits and retries itself.',
        facts: [{ v: 'Saved', l: 'order' }, { v: String(saga.compensation_rounds || 0), l: 'retry rounds' }] };
    case 'FAILED':
      return { tone: 'bad', title: 'Needs a human.', why: 'Rollback failed too many times. Flagged instead of guessed.',
        facts: [{ v: String(saga.compensation_rounds || 0), l: 'retry rounds' }] };
    default: return null;
  }
}
