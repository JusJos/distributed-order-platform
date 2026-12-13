import React, { useEffect, useRef } from 'react';
import { STATIONS, STATE_LABEL, isTerminal, narrate, sameLine, stationStates, fmtMs, elapsed } from '../story';

export function Journey({ active, shown, verdict: vd, parked, restored, tech, onSkip, onRestore }) {
  const { saga, events, product, qty, amount, scenario } = active;
  const finished = isTerminal(saga.status) && shown.length >= events.length;
  const states = stationStates(shown, finished);
  const t0 = events[0]?.created_at;
  const feedRef = useRef(null);

  useEffect(() => { const f = feedRef.current; if (f) f.scrollTop = f.scrollHeight; }, [shown.length]);

  // Collapse repeats ("Retrying." x6) into one line with a counter, unless showing raw events.
  const lines = [];
  shown.forEach((e, i) => {
    const n = narrate(e);
    if (!n && !tech) return;
    const last = lines[lines.length - 1];
    if (!tech && last && sameLine(last.n, n)) last.count += 1;
    else lines.push({ e, i, n: n || { tone: 'info', who: null, text: '' }, count: 1 });
  });

  return (
    <div className="journey">
      <p className="meta">
        {product.name} ×{qty} · ${amount.toLocaleString('en-US', { minimumFractionDigits: 2 })} · broke: {scenario.title.toLowerCase()}
        {tech && <code> · saga {saga.saga_id}</code>}
      </p>

      <div className="stations">
        {STATIONS.map((s, i) => (
          <div key={s.id} className={`st ${states[s.id]}`}>
            <span className="n">0{i + 1}</span>
            <b>{s.name}</b>
            <span className="s">{STATE_LABEL[states[s.id]]}</span>
          </div>
        ))}
      </div>

      <ol className="feed" ref={feedRef}>
        {lines.map(({ e, i, n, count }) => (
          <li key={i} className={n.tone}>
            <time>{t0 ? `+${fmtMs(elapsed(t0, e.created_at))}` : ''}</time>
            <span className="who">{n.who || 'Order'}</span>
            <span className="tx">
              {n.text}{count > 1 && <em> ×{count}</em>}
              {tech && <code>{e.event_type}{e.payload && Object.keys(e.payload).length ? ` ${JSON.stringify(e.payload)}` : ''}</code>}
            </span>
          </li>
        ))}
        {!finished && !parked && <li className="info live"><time /><span className="who" /><span className="tx">…</span></li>}
      </ol>
      {shown.length < events.length && <button className="skip" onClick={onSkip}>Skip to end →</button>}

      {vd && (
        <div className={`vd ${vd.tone}`}>
          <div>
            <h3 className="disp">{vd.title}</h3>
            {vd.why && <p className="why">{vd.why}</p>}
          </div>
          <div className="facts">
            {vd.facts.map((f) => <div key={f.l}><b>{f.v}</b><span>{f.l}</span></div>)}
          </div>
          {parked && !restored && <button className="go" onClick={onRestore}>Bring payment back <b>→</b></button>}
          {parked && restored && <p className="why"><b>Payment is back.</b> The next automatic retry (under a minute) finishes the refund. Keep watching.</p>}
        </div>
      )}

      {tech && (
        <details className="raw"><summary>Raw saga record</summary><pre>{JSON.stringify(saga, null, 2)}</pre></details>
      )}
    </div>
  );
}
