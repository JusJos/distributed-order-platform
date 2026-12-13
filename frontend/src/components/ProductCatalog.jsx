import React, { useState } from 'react';
import { ShoppingBag, Zap, AlertTriangle, Check, PackageCheck } from 'lucide-react';

const PRODUCTS = [
  {
    id: 'b1000000-0000-0000-0000-000000000001',
    sku: 'MAC-PRO-16',
    name: 'MacBook Pro 16"',
    desc: 'Apple M3 Max chip, 36GB RAM, 1TB SSD',
    price: 2499.00,
    stock: 50,
    category: '💻 Laptops'
  },
  {
    id: 'b2000000-0000-0000-0000-000000000002',
    sku: 'SONY-WH5',
    name: 'Sony WH-1000XM5',
    desc: 'Wireless Noise Canceling Headphones, Black',
    price: 398.00,
    stock: 200,
    category: '🎧 Audio'
  },
  {
    id: 'b3000000-0000-0000-0000-000000000003',
    sku: 'SAM-S24',
    name: 'Samsung Galaxy S24',
    desc: '256GB Unlocked Android Smartphone',
    price: 799.99,
    stock: 150,
    category: '📱 Phones'
  },
  {
    id: 'b4000000-0000-0000-0000-000000000004',
    sku: 'IPAD-AIR-5',
    name: 'iPad Air 10.9"',
    desc: 'Liquid Retina display, M1 chip, 64GB',
    price: 599.00,
    stock: 120,
    category: '📱 Tablets'
  },
  {
    id: 'b5000000-0000-0000-0000-000000000005',
    sku: 'DELL-XPS15',
    name: 'Dell XPS 15',
    desc: '13th Gen Intel Core i7, 16GB RAM, 512GB SSD',
    price: 1499.00,
    stock: 75,
    category: '💻 Laptops'
  }
];

export function ProductCatalog({ onPlaceOrder, isPlacingOrder }) {
  const [quantities, setQuantities] = useState({
    'b1000000-0000-0000-0000-000000000001': 1,
    'b2000000-0000-0000-0000-000000000002': 1,
    'b3000000-0000-0000-0000-000000000003': 1,
    'b4000000-0000-0000-0000-000000000004': 1,
    'b5000000-0000-0000-0000-000000000005': 1
  });

  const [forceFailure, setForceFailure] = useState(false);

  const handleQtyChange = (productId, val) => {
    setQuantities(prev => ({ ...prev, [productId]: Math.max(1, parseInt(val) || 1) }));
  };

  const handleOrderClick = (product) => {
    const qty = forceFailure ? 99999 : (quantities[product.id] || 1);
    onPlaceOrder({
      customer_id: 'c0000000-0000-0000-0000-000000000001',
      amount: product.price * qty,
      items: [
        {
          product_id: product.id,
          quantity: qty
        }
      ]
    });
  };

  return (
    <div style={{ marginBottom: 36 }}>
      <div className="notion-h2">
        <span style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
          📦 Product Catalog & Order Trigger (Notion View)
        </span>

        {/* Force Failure Test Toggle */}
        <label style={{
          display: 'inline-flex',
          alignItems: 'center',
          gap: 8,
          fontSize: 13,
          fontWeight: 500,
          cursor: 'pointer',
          padding: '4px 10px',
          borderRadius: 4,
          backgroundColor: forceFailure ? 'var(--tag-red-bg)' : 'var(--bg-callout)',
          color: forceFailure ? 'var(--tag-red-text)' : 'var(--text-secondary)',
          border: '1px solid var(--border-color)',
          transition: 'all 0.15s ease'
        }}>
          <input
            type="checkbox"
            checked={forceFailure}
            onChange={(e) => setForceFailure(e.target.checked)}
            style={{ cursor: 'pointer' }}
          />
          <AlertTriangle size={14} />
          Force Stock Failure (Test Compensation Rollback)
        </label>
      </div>

      {forceFailure && (
        <div className="notion-callout" style={{ backgroundColor: 'var(--tag-red-bg)', color: 'var(--tag-red-text)', borderColor: 'rgba(224, 62, 62, 0.3)' }}>
          <AlertTriangle size={18} />
          <div>
            <strong>Test Mode Enabled:</strong> Clicking "Place Order" will attempt to reserve 99,999 items. This triggers an inventory stock failure and causes the Saga Engine to execute the <strong>Compensation Rollback workflow</strong>.
          </div>
        </div>
      )}

      {/* Notion Database Table View */}
      <div className="notion-table-wrapper">
        <table className="notion-table">
          <thead>
            <tr>
              <th>Category</th>
              <th>Product Name</th>
              <th>SKU</th>
              <th>Unit Price</th>
              <th>Stock On Hand</th>
              <th>Quantity</th>
              <th>Action</th>
            </tr>
          </thead>
          <tbody>
            {PRODUCTS.map(product => (
              <tr key={product.id}>
                <td>
                  <span className="notion-tag blue">{product.category}</span>
                </td>
                <td>
                  <div style={{ fontWeight: 600 }}>{product.name}</div>
                  <div style={{ fontSize: 12, color: 'var(--text-secondary)' }}>{product.desc}</div>
                </td>
                <td>
                  <span className="notion-tag purple">{product.sku}</span>
                </td>
                <td style={{ fontWeight: 600, fontFamily: 'var(--font-mono)' }}>
                  ${product.price.toFixed(2)}
                </td>
                <td>
                  <span className="notion-tag green">
                    <PackageCheck size={12} /> {product.stock} units
                  </span>
                </td>
                <td>
                  <input
                    type="number"
                    min="1"
                    max="10"
                    disabled={forceFailure}
                    value={forceFailure ? 99999 : quantities[product.id]}
                    onChange={(e) => handleQtyChange(product.id, e.target.value)}
                    style={{
                      width: 65,
                      padding: '4px 8px',
                      borderRadius: 4,
                      border: '1px solid var(--border-color)',
                      backgroundColor: 'var(--bg-primary)',
                      color: 'var(--text-primary)',
                      fontFamily: 'var(--font-mono)',
                      fontSize: 13
                    }}
                  />
                </td>
                <td>
                  <button
                    className={`notion-btn ${forceFailure ? 'notion-btn-danger' : 'notion-btn-primary'}`}
                    disabled={isPlacingOrder}
                    onClick={() => handleOrderClick(product)}
                  >
                    <Zap size={14} />
                    {isPlacingOrder ? 'Processing...' : forceFailure ? 'Test Fail' : 'Place Order'}
                  </button>
                </td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    </div>
  );
}
