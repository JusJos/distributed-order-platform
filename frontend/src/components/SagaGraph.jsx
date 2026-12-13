import React from 'react';
import { Database, CreditCard, Truck, Bell, Cpu, User, CheckCircle2, XCircle, RefreshCw, Clock } from 'lucide-react';

const NODES = [
  { id: 'ORCHESTRATOR', name: 'Saga Engine', port: 8080, icon: Cpu, desc: 'Central Coordinator' },
  { id: 'RESERVE_INVENTORY', name: 'Inventory Service', port: 8081, icon: Database, desc: 'Stock Reservation' },
  { id: 'PROCESS_PAYMENT', name: 'Payment Service', port: 8082, icon: CreditCard, desc: 'Ledger & Charge' },
  { id: 'SCHEDULE_SHIPPING', name: 'Shipping Service', port: 8083, icon: Truck, desc: '3PL Logistics' },
  { id: 'SEND_NOTIFICATION', name: 'Notification Service', port: 8084, icon: Bell, desc: 'Email / SMS Push' }
];

export function SagaGraph({ activeSaga, isPlacingOrder }) {
  const getStepStatus = (nodeId) => {
    if (!activeSaga) return 'idle';
    if (isPlacingOrder && activeSaga.saga_id && !activeSaga.status) return 'running';
    
    if (nodeId === 'ORCHESTRATOR') {
      if (activeSaga.status === 'COMPLETED') return 'completed';
      if (activeSaga.status === 'COMPENSATED') return 'compensated';
      if (activeSaga.status === 'FAILED') return 'failed';
      return 'running';
    }

    const stepRes = activeSaga.step_results?.[nodeId];
    if (stepRes) {
      if (stepRes.status === 'reserved' || stepRes.status === 'charged' || stepRes.status === 'scheduled' || stepRes.status === 'sent') {
        return 'completed';
      }
      if (stepRes.status === 'failed' || stepRes.error) {
        return 'failed';
      }
    }

    if (activeSaga.status === 'COMPENSATED' && !stepRes) {
      return 'idle';
    }

    return 'idle';
  };

  return (
    <div className="notion-graph-card">
      <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: 20 }}>
        <div>
          <h3 style={{ fontSize: 16, fontWeight: 600, margin: 0 }}>🕸️ Live Saga Workflow Graph</h3>
          <span style={{ fontSize: 13, color: 'var(--text-secondary)' }}>
            Real-time execution across 5 C++ microservices via HTTP & Redis
          </span>
        </div>
        {activeSaga && (
          <span className={`notion-tag ${
            activeSaga.status === 'COMPLETED' ? 'green' :
            activeSaga.status === 'COMPENSATED' ? 'yellow' :
            activeSaga.status === 'FAILED' ? 'red' : 'blue'
          }`}>
            {activeSaga.status === 'COMPLETED' ? '✅ COMPLETED' :
             activeSaga.status === 'COMPENSATED' ? '🔄 COMPENSATED' :
             activeSaga.status === 'FAILED' ? '❌ FAILED' : '⚡ EXECUTING...'}
          </span>
        )}
      </div>

      {/* Nodes Connection Row */}
      <div style={{
        display: 'flex',
        alignItems: 'center',
        justifyContent: 'space-between',
        flexWrap: 'wrap',
        gap: 12,
        position: 'relative',
        padding: '20px 10px'
      }}>
        {NODES.map((node, index) => {
          const Icon = node.icon;
          const status = getStepStatus(node.id);
          const isCurrent = isPlacingOrder && index === 1;

          return (
            <React.Fragment key={node.id}>
              {/* Node Card */}
              <div className={`notion-node ${status} ${isCurrent ? 'pulsing active' : ''}`} style={{ flex: '1 1 160px' }}>
                <div style={{
                  width: 36,
                  height: 36,
                  borderRadius: 6,
                  backgroundColor: 'var(--bg-callout)',
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  marginBottom: 8
                }}>
                  <Icon size={20} color={
                    status === 'completed' ? '#1c3829' :
                    status === 'failed' ? '#5d1715' :
                    status === 'compensated' ? '#402c1b' : 'var(--text-primary)'
                  } />
                </div>

                <div style={{ fontSize: 13, fontWeight: 600, textAlign: 'center' }}>
                  {node.name}
                </div>

                <div style={{ fontSize: 11, color: 'var(--text-secondary)', marginBottom: 8 }}>
                  Port :{node.port}
                </div>

                {/* Status Indicator */}
                <div style={{ fontSize: 11 }}>
                  {status === 'completed' && (
                    <span className="notion-tag green"><CheckCircle2 size={11} /> Success</span>
                  )}
                  {status === 'failed' && (
                    <span className="notion-tag red"><XCircle size={11} /> Failed</span>
                  )}
                  {status === 'compensated' && (
                    <span className="notion-tag yellow"><RefreshCw size={11} /> Compensated</span>
                  )}
                  {status === 'running' && (
                    <span className="notion-tag blue"><Clock size={11} className="spinning" /> Active</span>
                  )}
                  {status === 'idle' && (
                    <span className="notion-tag" style={{ color: 'var(--text-tertiary)' }}>Ready</span>
                  )}
                </div>
              </div>

              {/* Arrow Connector between nodes */}
              {index < NODES.length - 1 && (
                <div style={{
                  display: 'flex',
                  alignItems: 'center',
                  justifyContent: 'center',
                  color: status === 'completed' ? '#2e7559' : 'var(--text-tertiary)',
                  fontSize: 18,
                  fontWeight: 'bold'
                }}>
                  ➔
                </div>
              )}
            </React.Fragment>
          );
        })}
      </div>

      {/* Active Saga Execution Summary */}
      {activeSaga && (
        <div style={{
          marginTop: 20,
          padding: 14,
          borderRadius: 4,
          backgroundColor: 'var(--bg-primary)',
          border: '1px solid var(--border-color)',
          fontSize: 13,
          fontFamily: 'var(--font-mono)'
        }}>
          <div><strong>SAGA_ID:</strong> {activeSaga.saga_id}</div>
          <div style={{ marginTop: 4 }}>
            <strong>STEP RESULTS:</strong> {JSON.stringify(activeSaga.step_results || {})}
          </div>
        </div>
      )}
    </div>
  );
}
