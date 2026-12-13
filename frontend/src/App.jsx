import React, { useState, useEffect } from 'react';
import confetti from 'canvas-confetti';
import { Moon, Sun, Layers, Database, Cpu, ShieldCheck, Sparkles, Server, Terminal, ExternalLink } from 'lucide-react';
import { SagaGraph } from './components/SagaGraph';
import { ProductCatalog } from './components/ProductCatalog';
import { OrderHistory } from './components/OrderHistory';
import { ServiceHealthBar } from './components/ServiceHealthBar';

export default function App() {
  const [theme, setTheme] = useState('light');
  const [orders, setOrders] = useState([]);
  const [activeSaga, setActiveSaga] = useState(null);
  const [isPlacingOrder, setIsPlacingOrder] = useState(false);

  useEffect(() => {
    document.documentElement.setAttribute('data-theme', theme);
  }, [theme]);

  const toggleTheme = () => {
    setTheme(prev => (prev === 'light' ? 'dark' : 'light'));
  };

  // Trigger Live Order Placement via HTTP POST to 8080
  const handlePlaceOrder = async (orderPayload) => {
    setIsPlacingOrder(true);
    setActiveSaga({
      saga_id: 'pending...',
      saga_name: 'place_order',
      status: 'RUNNING',
      payload: orderPayload,
      step_results: {}
    });

    try {
      // The API is asynchronous: POST returns 202 + saga_id, then we poll until a terminal state.
      // The Idempotency-Key makes a retried click/request safe: same key -> same order, one charge.
      const res = await fetch('/api/v1/orders', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json', 'Idempotency-Key': crypto.randomUUID() },
        body: JSON.stringify(orderPayload)
      });
      const text = await res.text();
      let data;
      try {
        data = JSON.parse(text);
      } catch (e) {
        throw new Error(`Server returned status ${res.status}: ${text || 'Empty response'}`);
      }
      if (!res.ok) throw new Error(data.error || `Server returned status ${res.status}`);

      const TERMINAL = ['COMPLETED', 'COMPENSATED', 'FAILED', 'TIMED_OUT'];
      const deadline = Date.now() + 60000;
      while (!TERMINAL.includes(data.status) && Date.now() < deadline) {
        await new Promise(r => setTimeout(r, 300));
        const poll = await fetch(`/api/v1/orders/${data.saga_id}`);
        if (poll.ok) {
          data = await poll.json();
          setActiveSaga(data);   // the graph updates live as steps complete
        }
      }

      setActiveSaga(data);
      setOrders(prev => [data, ...prev]);

      if (data.status === 'COMPLETED') {
        confetti({
          particleCount: 80,
          spread: 70,
          origin: { y: 0.6 }
        });
      }
    } catch (err) {
      console.error('Order Saga placement error:', err);
      const errSaga = {
        saga_id: 'ERR-' + Date.now(),
        saga_name: 'place_order',
        status: 'FAILED',
        payload: orderPayload,
        step_results: {
          ORCHESTRATOR: { status: 'failed', error: err.message }
        }
      };
      setActiveSaga(errSaga);
      setOrders(prev => [errSaga, ...prev]);
    } finally {
      setIsPlacingOrder(false);
    }
  };

  return (
    <div className="notion-wrapper">
      {/* Top Floating Notion Navigation Bar */}
      <div className="notion-topbar">
        <div style={{ display: 'flex', alignItems: 'center', gap: 10, fontSize: 13, color: 'var(--text-secondary)' }}>
          <span>Workspace</span>
          <span>/</span>
          <span>Distributed Order Processing Platform</span>
          <span>/</span>
          <span style={{ color: 'var(--text-primary)', fontWeight: 600 }}>🛍️ Live Saga Monitor</span>
        </div>

        <div style={{ display: 'flex', alignItems: 'center', gap: 12 }}>
          <button className="notion-btn" onClick={toggleTheme} style={{ padding: '4px 10px', fontSize: 13 }}>
            {theme === 'light' ? <Moon size={14} /> : <Sun size={14} />}
            <span>{theme === 'light' ? 'Dark' : 'Light'} Mode</span>
          </button>
        </div>
      </div>

      {/* Notion Cover Image */}
      <div className="notion-cover"></div>

      {/* Main Notion Page */}
      <main className="notion-page">
        {/* Page Icon */}
        <div className="notion-icon-wrapper" title="Click icon to switch emoji">
          🛍️
        </div>

        {/* Page Title */}
        <h1 className="notion-title">Distributed Order Processing Platform</h1>
        <div style={{ fontSize: 15, color: 'var(--text-secondary)', marginBottom: 20 }}>
          High-performance distributed transaction engine built with C++20 microservices, PostgreSQL 18, and Redis.
        </div>

        {/* Notion Page Properties */}
        <div className="notion-properties">
          <div className="notion-prop-item">
            <span className="notion-prop-label"><Layers size={14} /> Architecture</span>
            <span className="notion-tag blue">Choreographed & Orchestrated Saga</span>
          </div>
          <div className="notion-prop-item">
            <span className="notion-prop-label"><Database size={14} /> Persistence</span>
            <span className="notion-tag green">PostgreSQL 18 + Redis 5</span>
          </div>
          <div className="notion-prop-item">
            <span className="notion-prop-label"><Cpu size={14} /> Core Runtime</span>
            <span className="notion-tag purple">Native C++20 Microservices</span>
          </div>
          <div className="notion-prop-item">
            <span className="notion-prop-label"><ShieldCheck size={14} /> Patterns</span>
            <span className="notion-tag yellow">Circuit Breakers & Exponential Backoff</span>
          </div>
        </div>

        {/* Notion Callout Banner */}
        <div className="notion-callout">
          <div className="notion-callout-icon">💡</div>
          <div>
            <strong>Interactive Saga Workflow Engine:</strong> Select any product from the catalog below to place an order.
            The page sends a real-time request to the C++ <code>saga-engine</code> on <code>port 8080</code>, which orchestrates inventory reservation, double-entry payment ledger charging, shipping scheduling, and notification delivery across 5 isolated microservices.
          </div>
        </div>

        {/* Live Microservices Discovery & Health Bar */}
        <ServiceHealthBar />

        {/* Live Saga Workflow Graph Visualizer */}
        <SagaGraph activeSaga={activeSaga} isPlacingOrder={isPlacingOrder} />

        {/* Notion Product Catalog Database View */}
        <ProductCatalog onPlaceOrder={handlePlaceOrder} isPlacingOrder={isPlacingOrder} />

        {/* Notion Order Audit Log Database */}
        <OrderHistory orders={orders} />
      </main>
    </div>
  );
}
