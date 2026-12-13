import React, { useState, useEffect } from 'react';
import { Activity, Server, Database, RefreshCw, CheckCircle, AlertCircle } from 'lucide-react';

const SERVICES = [
  { name: 'Saga Engine', port: 8080 },
  { name: 'Inventory Service', port: 8081 },
  { name: 'Payment Service', port: 8082 },
  { name: 'Shipping Service', port: 8083 },
  { name: 'Notification Service', port: 8084 }
];

export function ServiceHealthBar() {
  const [healthStatus, setHealthStatus] = useState({});
  const [isChecking, setIsChecking] = useState(false);

  const checkHealth = async () => {
    setIsChecking(true);
    const newStatus = {};
    for (const s of SERVICES) {
      try {
        const start = performance.now();
        const res = await fetch(`http://127.0.0.1:${s.port}/health`, { method: 'GET' });
        const latency = Math.round(performance.now() - start);
        if (res.ok) {
          newStatus[s.port] = { status: 'healthy', latency };
        } else {
          newStatus[s.port] = { status: 'down', latency };
        }
      } catch (e) {
        newStatus[s.port] = { status: 'down', latency: 0 };
      }
    }
    setHealthStatus(newStatus);
    setIsChecking(false);
  };

  useEffect(() => {
    checkHealth();
    const interval = setInterval(checkHealth, 10000);
    return () => clearInterval(interval);
  }, []);

  return (
    <div style={{
      display: 'flex',
      alignItems: 'center',
      justifyContent: 'space-between',
      flexWrap: 'wrap',
      gap: 12,
      padding: '12px 18px',
      backgroundColor: 'var(--bg-secondary)',
      border: '1px solid var(--border-color)',
      borderRadius: 6,
      marginBottom: 28,
      fontSize: 13
    }}>
      <div style={{ display: 'flex', alignItems: 'center', gap: 8, fontWeight: 600 }}>
        <Activity size={16} color="var(--accent-blue)" />
        <span>Microservices Discovery & Health Matrix:</span>
      </div>

      <div style={{ display: 'flex', alignItems: 'center', gap: 12, flexWrap: 'wrap' }}>
        {SERVICES.map(s => {
          const st = healthStatus[s.port];
          const isHealthy = st?.status === 'healthy';

          return (
            <div key={s.port} style={{
              display: 'flex',
              alignItems: 'center',
              gap: 6,
              padding: '4px 10px',
              borderRadius: 4,
              backgroundColor: isHealthy ? 'var(--tag-green-bg)' : 'var(--tag-red-bg)',
              color: isHealthy ? 'var(--tag-green-text)' : 'var(--tag-red-text)',
              fontSize: 12,
              fontWeight: 500
            }}>
              <Server size={12} />
              <span>{s.name} (:{s.port})</span>
              {isHealthy ? <CheckCircle size={12} /> : <AlertCircle size={12} />}
              {isHealthy && <span style={{ opacity: 0.7, fontSize: 10 }}>({st.latency}ms)</span>}
            </div>
          );
        })}

        <button
          onClick={checkHealth}
          className="notion-btn"
          style={{ padding: '4px 8px', fontSize: 12 }}
          title="Refresh microservices health check"
        >
          <RefreshCw size={12} className={isChecking ? 'spinning' : ''} />
        </button>
      </div>
    </div>
  );
}
