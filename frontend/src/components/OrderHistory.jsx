import React, { useState } from 'react';
import { History, ChevronDown, ChevronRight, CheckCircle2, RefreshCw, XCircle, FileText, Database, ShieldCheck } from 'lucide-react';

export function OrderHistory({ orders }) {
  const [expandedId, setExpandedId] = useState(null);

  const toggleExpand = (id) => {
    setExpandedId(expandedId === id ? null : id);
  };

  return (
    <div style={{ marginBottom: 36 }}>
      <div className="notion-h2">
        <span style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
          📊 Order Audit Log & Saga Executions (PostgreSQL / Redis View)
        </span>
        <span className="notion-tag" style={{ color: 'var(--text-secondary)' }}>
          {orders.length} Total Executions
        </span>
      </div>

      {orders.length === 0 ? (
        <div className="notion-callout" style={{ justifyContent: 'center', color: 'var(--text-secondary)' }}>
          <History size={18} />
          <span>No order sagas executed yet. Click <strong>Place Order</strong> above to trigger the workflow.</span>
        </div>
      ) : (
        <div className="notion-table-wrapper">
          <table className="notion-table">
            <thead>
              <tr>
                <th style={{ width: 40 }}></th>
                <th>Saga ID</th>
                <th>Workflow</th>
                <th>Status</th>
                <th>Step Progress</th>
                <th>Amount</th>
                <th>Execution Time</th>
              </tr>
            </thead>
            <tbody>
              {orders.map((order) => {
                const isExpanded = expandedId === order.saga_id;
                const status = order.status;

                return (
                  <React.Fragment key={order.saga_id}>
                    <tr onClick={() => toggleExpand(order.saga_id)} style={{ cursor: 'pointer' }}>
                      <td style={{ textAlign: 'center' }}>
                        {isExpanded ? <ChevronDown size={14} /> : <ChevronRight size={14} />}
                      </td>
                      <td>
                        <span style={{ fontFamily: 'var(--font-mono)', fontSize: 13, fontWeight: 600 }}>
                          {order.saga_id.substring(0, 8)}...
                        </span>
                      </td>
                      <td>
                        <span className="notion-tag purple">{order.saga_name || 'place_order'}</span>
                      </td>
                      <td>
                        <span className={`notion-tag ${
                          status === 'COMPLETED' ? 'green' :
                          status === 'COMPENSATED' ? 'yellow' : 'red'
                        }`}>
                          {status === 'COMPLETED' && <CheckCircle2 size={12} />}
                          {status === 'COMPENSATED' && <RefreshCw size={12} />}
                          {status === 'FAILED' && <XCircle size={12} />}
                          {status}
                        </span>
                      </td>
                      <td>
                        <div style={{ fontSize: 12, color: 'var(--text-secondary)' }}>
                          Step {order.current_step_index || 4} of 4
                        </div>
                      </td>
                      <td style={{ fontFamily: 'var(--font-mono)', fontWeight: 600 }}>
                        ${(order.payload?.amount || 2499.0).toFixed(2)}
                      </td>
                      <td style={{ fontSize: 12, color: 'var(--text-secondary)' }}>
                        {new Date(order.updated_at || order.created_at || Date.now()).toLocaleTimeString()}
                      </td>
                    </tr>

                    {/* Expanded Detail Drawer */}
                    {isExpanded && (
                      <tr>
                        <td colSpan={7} style={{ backgroundColor: 'var(--bg-callout)', padding: 18 }}>
                          <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fit, minmax(300px, 1fr))', gap: 16 }}>
                            
                            {/* Step Results Breakdown */}
                            <div>
                              <h4 style={{ fontSize: 13, fontWeight: 600, marginBottom: 8, display: 'flex', alignItems: 'center', gap: 6 }}>
                                <ShieldCheck size={14} color="#2e7559" /> Step Results Breakdown
                              </h4>
                              <div style={{ fontSize: 12, fontFamily: 'var(--font-mono)', display: 'flex', flexDirection: 'column', gap: 6 }}>
                                {order.step_results && Object.entries(order.step_results).map(([step, res]) => (
                                  <div key={step} style={{
                                    padding: '6px 10px',
                                    borderRadius: 4,
                                    border: '1px solid var(--border-color)',
                                    backgroundColor: 'var(--bg-primary)'
                                  }}>
                                    <div style={{ fontWeight: 600, color: 'var(--text-primary)' }}>{step}:</div>
                                    <div style={{ color: res.status === 'failed' ? '#e03e3e' : '#2e7559' }}>
                                      {JSON.stringify(res)}
                                    </div>
                                  </div>
                                ))}
                              </div>
                            </div>

                            {/* Raw JSON Audit Payload */}
                            <div>
                              <h4 style={{ fontSize: 13, fontWeight: 600, marginBottom: 8, display: 'flex', alignItems: 'center', gap: 6 }}>
                                <FileText size={14} color="var(--accent-blue)" /> Raw PostgreSQL / Redis Payload
                              </h4>
                              <pre className="notion-code" style={{ maxHeight: 180, margin: 0 }}>
                                {JSON.stringify(order, null, 2)}
                              </pre>
                            </div>

                          </div>
                        </td>
                      </tr>
                    )}
                  </React.Fragment>
                );
              })}
            </tbody>
          </table>
        </div>
      )}
    </div>
  );
}
