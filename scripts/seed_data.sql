-- =====================================================================================
-- Distributed Order Processing Platform - Seed Data
-- =====================================================================================

-- -------------------------------------------------------------------------------------
-- 1. Seed SAGA Definitions
-- -------------------------------------------------------------------------------------
-- Defines the primary 'PlaceOrder' saga workflow metadata
INSERT INTO saga.saga_definitions (saga_name, version, description, timeout_seconds)
VALUES 
    ('place_order', 1, 'Main saga orchestrating payment, inventory reservation, and shipping for customer orders', 300)
ON CONFLICT (saga_name, version) DO NOTHING;


-- -------------------------------------------------------------------------------------
-- 2. Seed Ledger Accounts
-- -------------------------------------------------------------------------------------
-- Create the fundamental chart of accounts required for e-commerce transactions

-- Using fixed UUIDs for core system accounts to make querying predictable
INSERT INTO ledger.accounts (account_id, code, name, type, currency, is_active)
VALUES 
    ('a1000000-0000-0000-0000-000000000001', '1000', 'Cash on Hand', 'ASSET', 'USD', TRUE),
    ('a1200000-0000-0000-0000-000000000002', '1200', 'Accounts Receivable', 'ASSET', 'USD', TRUE),
    ('a2100000-0000-0000-0000-000000000003', '2100', 'Customer Deposits', 'LIABILITY', 'USD', TRUE),
    ('a4000000-0000-0000-0000-000000000004', '4000', 'Sales Revenue', 'REVENUE', 'USD', TRUE),
    ('a4100000-0000-0000-0000-000000000005', '4100', 'Shipping Revenue', 'REVENUE', 'USD', TRUE),
    ('a5000000-0000-0000-0000-000000000006', '5000', 'Refund Expense', 'EXPENSE', 'USD', TRUE),
    ('a5100000-0000-0000-0000-000000000007', '5100', 'Shipping Cost', 'EXPENSE', 'USD', TRUE)
ON CONFLICT (code) DO NOTHING;

-- Create sample customer accounts (represented as liability sub-ledgers for deposits/store credit)
INSERT INTO ledger.accounts (account_id, code, name, type, currency, is_active)
VALUES 
    ('c0000000-0000-0000-0000-000000000001', 'customer_001', 'Customer 001 Account', 'LIABILITY', 'USD', TRUE),
    ('c0000000-0000-0000-0000-000000000002', 'customer_002', 'Customer 002 Account', 'LIABILITY', 'USD', TRUE),
    ('c0000000-0000-0000-0000-000000000003', 'customer_003', 'Customer 003 Account', 'LIABILITY', 'USD', TRUE)
ON CONFLICT (code) DO NOTHING;


-- -------------------------------------------------------------------------------------
-- 3. Seed Inventory (Products & Stock)
-- -------------------------------------------------------------------------------------

-- Insert 5 realistic tech products
-- Using CTEs to safely insert products and immediately link their stock items
WITH inserted_products AS (
    INSERT INTO inventory.products (product_id, sku, name, description, unit_price, is_active)
    VALUES 
        ('b1000000-0000-0000-0000-000000000001', 'MAC-PRO-16', 'MacBook Pro 16"', 'Apple M3 Max chip, 36GB RAM, 1TB SSD', 2499.00, TRUE),
        ('b2000000-0000-0000-0000-000000000002', 'SONY-WH5', 'Sony WH-1000XM5', 'Wireless Noise Canceling Headphones, Black', 398.00, TRUE),
        ('b3000000-0000-0000-0000-000000000003', 'SAM-S24', 'Samsung Galaxy S24', '256GB Unlocked Android Smartphone', 799.99, TRUE),
        ('b4000000-0000-0000-0000-000000000004', 'IPAD-AIR-5', 'iPad Air', '10.9-inch display, M1 chip, 64GB', 599.00, TRUE),
        ('b5000000-0000-0000-0000-000000000005', 'DELL-XPS15', 'Dell XPS 15', '13th Gen Intel Core i7, 16GB RAM, 512GB SSD', 1499.00, TRUE)
    ON CONFLICT (sku) DO UPDATE 
    SET 
        name = EXCLUDED.name, 
        unit_price = EXCLUDED.unit_price 
    RETURNING product_id, sku
)
-- Seed stock levels for the newly inserted products
INSERT INTO inventory.stock_items (product_id, quantity_on_hand, quantity_reserved)
SELECT 
    product_id,
    CASE 
        WHEN sku = 'MAC-PRO-16' THEN 50
        WHEN sku = 'SONY-WH5' THEN 200
        WHEN sku = 'SAM-S24' THEN 150
        WHEN sku = 'IPAD-AIR-5' THEN 120
        WHEN sku = 'DELL-XPS15' THEN 75
        ELSE 100 
    END as qty_on_hand,
    0 as qty_reserved
FROM inserted_products
ON CONFLICT (product_id) DO NOTHING;

-- =====================================================================================
-- End of Seed Script
-- =====================================================================================
