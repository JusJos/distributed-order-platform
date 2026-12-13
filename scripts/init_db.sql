-- =====================================================================================
-- Distributed Order Processing Platform - Initial Database Schema
-- =====================================================================================

-- -------------------------------------------------------------------------------------
-- Extensions
-- -------------------------------------------------------------------------------------
-- pgcrypto: Provides cryptographic functions and UUID generation (gen_random_uuid)
CREATE EXTENSION IF NOT EXISTS "pgcrypto";
-- citext: Provides a case-insensitive character string type
CREATE EXTENSION IF NOT EXISTS "citext";

-- -------------------------------------------------------------------------------------
-- Schemas
-- -------------------------------------------------------------------------------------
-- Segregating tables into schemas per domain bounds context (Microservices patterns)
CREATE SCHEMA IF NOT EXISTS saga;
CREATE SCHEMA IF NOT EXISTS ledger;
CREATE SCHEMA IF NOT EXISTS inventory;
CREATE SCHEMA IF NOT EXISTS shipping;
CREATE SCHEMA IF NOT EXISTS messaging;
CREATE SCHEMA IF NOT EXISTS common;


-- =====================================================================================
-- SAGA ENGINE
-- Coordinates distributed transactions across multiple microservices
-- =====================================================================================

-- saga.saga_definitions: Stores the metadata and versioning for distributed sagas
CREATE TABLE IF NOT EXISTS saga.saga_definitions (
    saga_name VARCHAR(64) NOT NULL,
    version INT NOT NULL,
    description TEXT,
    timeout_seconds INT NOT NULL DEFAULT 300,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (saga_name, version)
);

-- saga.saga_instances: Tracks the current state of a running saga
CREATE TABLE IF NOT EXISTS saga.saga_instances (
    saga_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    saga_name VARCHAR(64) NOT NULL,
    version INT NOT NULL,
    current_step VARCHAR(64),
    status VARCHAR(32) NOT NULL CHECK (status IN ('STARTED', 'RUNNING', 'COMPLETED', 'COMPENSATING', 'COMPENSATED', 'FAILED', 'TIMED_OUT')),
    payload JSONB,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    state JSONB,                      -- full SagaInstance snapshot (step results, step index) for crash recovery
    lease_owner VARCHAR(128),         -- worker currently executing this saga
    lease_expires_at TIMESTAMPTZ,     -- expired lease = worker died -> another worker resumes it
    FOREIGN KEY (saga_name, version) REFERENCES saga.saga_definitions (saga_name, version)
);

CREATE INDEX idx_saga_instances_status ON saga.saga_instances(status);
CREATE INDEX idx_saga_instances_saga_name ON saga.saga_instances(saga_name, version);
-- Work queue: workers claim non-terminal sagas with FOR UPDATE SKIP LOCKED
CREATE INDEX idx_saga_instances_claimable ON saga.saga_instances(created_at)
    WHERE status IN ('STARTED', 'RUNNING', 'COMPENSATING');

-- saga.engines: live orchestrator processes. The heartbeat proves liveness (no two live engines
-- may share an id) and renews the leases of sagas the engine is executing.
CREATE TABLE IF NOT EXISTS saga.engines (
    engine_id VARCHAR(100) PRIMARY KEY,
    workers INT NOT NULL DEFAULT 0,
    started_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    heartbeat_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

-- saga.saga_events: Append-only event log for auditing and rebuilding saga state
CREATE TABLE IF NOT EXISTS saga.saga_events (
    event_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    saga_id UUID NOT NULL REFERENCES saga.saga_instances(saga_id) ON DELETE CASCADE,
    step_name VARCHAR(64) NOT NULL,
    event_type VARCHAR(128) NOT NULL,
    payload JSONB,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX idx_saga_events_saga_id ON saga.saga_events(saga_id);
CREATE INDEX idx_saga_events_created_at ON saga.saga_events(created_at);


-- =====================================================================================
-- LEDGER (FINANCE)
-- Double-entry accounting system for tracking financial transactions
-- =====================================================================================

-- ledger.accounts: Chart of accounts
CREATE TABLE IF NOT EXISTS ledger.accounts (
    account_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    code VARCHAR(32) UNIQUE NOT NULL,
    name VARCHAR(128) NOT NULL,
    type VARCHAR(32) NOT NULL CHECK (type IN ('ASSET', 'LIABILITY', 'EQUITY', 'REVENUE', 'EXPENSE')),
    currency VARCHAR(3) NOT NULL DEFAULT 'USD',
    is_active BOOLEAN NOT NULL DEFAULT TRUE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

-- ledger.journal_entries: Groups debits and credits into a single logical transaction
CREATE TABLE IF NOT EXISTS ledger.journal_entries (
    journal_entry_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    reference_id VARCHAR(128) UNIQUE NOT NULL, -- e.g., Order ID or Payment ID
    description TEXT,
    status VARCHAR(32) NOT NULL CHECK (status IN ('DRAFT', 'POSTED', 'VOIDED')),
    posted_at TIMESTAMPTZ,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX idx_journal_entries_status ON ledger.journal_entries(status) WHERE status = 'DRAFT';

-- ledger.ledger_entries: Individual debit or credit line items
CREATE TABLE IF NOT EXISTS ledger.ledger_entries (
    entry_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    journal_entry_id UUID NOT NULL REFERENCES ledger.journal_entries(journal_entry_id) ON DELETE CASCADE,
    account_id UUID NOT NULL REFERENCES ledger.accounts(account_id),
    entry_type VARCHAR(6) NOT NULL CHECK (entry_type IN ('DEBIT', 'CREDIT')),
    amount NUMERIC(18,4) NOT NULL CHECK (amount > 0),
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX idx_ledger_entries_journal_entry ON ledger.ledger_entries(journal_entry_id);
CREATE INDEX idx_ledger_entries_account ON ledger.ledger_entries(account_id);


-- =====================================================================================
-- INVENTORY
-- Tracks product catalog, warehouse stock, and order reservations
-- =====================================================================================

-- inventory.products: Master product catalog
CREATE TABLE IF NOT EXISTS inventory.products (
    product_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    sku VARCHAR(64) UNIQUE NOT NULL,
    name VARCHAR(255) NOT NULL,
    description TEXT,
    unit_price NUMERIC(18,4) NOT NULL,
    is_active BOOLEAN NOT NULL DEFAULT TRUE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

-- inventory.stock_items: Tracks physical quantity of products
CREATE TABLE IF NOT EXISTS inventory.stock_items (
    stock_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    product_id UUID UNIQUE NOT NULL REFERENCES inventory.products(product_id),
    quantity_on_hand INT NOT NULL DEFAULT 0 CHECK (quantity_on_hand >= 0),
    quantity_reserved INT NOT NULL DEFAULT 0 CHECK (quantity_reserved >= 0),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CONSTRAINT chk_reserved_le_on_hand CHECK (quantity_reserved <= quantity_on_hand)
);

-- inventory.stock_reservations: Soft-locks inventory during the order saga
CREATE TABLE IF NOT EXISTS inventory.stock_reservations (
    reservation_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    product_id UUID NOT NULL REFERENCES inventory.products(product_id),
    order_id UUID NOT NULL,
    quantity INT NOT NULL CHECK (quantity > 0),
    status VARCHAR(32) NOT NULL CHECK (status IN ('PENDING', 'CONFIRMED', 'CANCELLED', 'EXPIRED')),
    expires_at TIMESTAMPTZ,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX idx_stock_reservations_order ON inventory.stock_reservations(order_id);
CREATE INDEX idx_stock_reservations_product ON inventory.stock_reservations(product_id);
-- Partial index to quickly find expired/pending reservations
CREATE INDEX idx_stock_reservations_pending ON inventory.stock_reservations(status, expires_at) WHERE status = 'PENDING';


-- =====================================================================================
-- SHIPPING
-- Tracks outbound deliveries and interacts with third-party logistics (3PL)
-- =====================================================================================

-- shipping.shipments: High-level shipment record
CREATE TABLE IF NOT EXISTS shipping.shipments (
    shipment_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    order_id UUID UNIQUE NOT NULL,
    carrier VARCHAR(64),
    tracking_number VARCHAR(128),
    status VARCHAR(32) NOT NULL CHECK (status IN ('CREATED', 'LABEL_GENERATED', 'SHIPPED', 'IN_TRANSIT', 'DELIVERED', 'FAILED', 'CANCELLED')),
    recipient_name VARCHAR(128) NOT NULL,
    shipping_address JSONB NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX idx_shipments_tracking ON shipping.shipments(tracking_number);

-- shipping.shipment_tracking_events: Granular tracking updates from carriers
CREATE TABLE IF NOT EXISTS shipping.shipment_tracking_events (
    event_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    shipment_id UUID NOT NULL REFERENCES shipping.shipments(shipment_id) ON DELETE CASCADE,
    status VARCHAR(32) NOT NULL,
    location VARCHAR(255),
    description TEXT,
    event_timestamp TIMESTAMPTZ NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP
);

CREATE INDEX idx_shipment_tracking_shipment ON shipping.shipment_tracking_events(shipment_id);


-- =====================================================================================
-- MESSAGING (OUTBOX / DEAD LETTER QUEUE)
-- Transactional Outbox pattern ensures guaranteed message delivery to brokers (e.g. Kafka)
-- =====================================================================================

-- messaging.outbox_events: Events meant to be published asynchronously
CREATE TABLE IF NOT EXISTS messaging.outbox_events (
    outbox_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    aggregate_type VARCHAR(64) NOT NULL,
    aggregate_id VARCHAR(128) NOT NULL,
    event_type VARCHAR(128) NOT NULL,
    payload JSONB NOT NULL,
    status VARCHAR(32) NOT NULL DEFAULT 'PENDING' CHECK (status IN ('PENDING', 'PROCESSED', 'FAILED')),
    retry_count INT NOT NULL DEFAULT 0,
    error_reason TEXT,
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    processed_at TIMESTAMPTZ
);

-- Partial index for polling outbox worker to fetch unprocessed messages quickly
CREATE INDEX idx_outbox_events_pending ON messaging.outbox_events(created_at) WHERE status = 'PENDING';

-- messaging.dead_letter_queue: Failed messages requiring manual intervention
CREATE TABLE IF NOT EXISTS messaging.dead_letter_queue (
    dlq_id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    source_service VARCHAR(64) NOT NULL,
    saga_id UUID,
    message_id VARCHAR(128) NOT NULL,
    event_type VARCHAR(128) NOT NULL,
    payload JSONB,
    error_message TEXT,
    stack_trace TEXT,
    retry_count INT NOT NULL DEFAULT 0,
    status VARCHAR(32) NOT NULL DEFAULT 'UNRESOLVED' CHECK (status IN ('UNRESOLVED', 'REPLAYED', 'DISCARDED')),
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    resolved_at TIMESTAMPTZ
);

CREATE INDEX idx_dlq_unresolved ON messaging.dead_letter_queue(status) WHERE status = 'UNRESOLVED';


-- =====================================================================================
-- COMMON (INFRASTRUCTURE)
-- =====================================================================================

-- common.idempotency_keys: Ensures API requests are not processed multiple times
CREATE TABLE IF NOT EXISTS common.idempotency_keys (
    idempotency_key VARCHAR(255) PRIMARY KEY,
    request_path VARCHAR(255) NOT NULL,
    request_hash VARCHAR(64) NOT NULL,
    response_code INT,
    response_body JSONB,
    status VARCHAR(32) NOT NULL CHECK (status IN ('PROCESSING', 'COMPLETED', 'FAILED')),
    created_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    expires_at TIMESTAMPTZ NOT NULL
);

-- Index for cleanup jobs to delete expired keys
CREATE INDEX idx_idempotency_keys_expires ON common.idempotency_keys(expires_at);

-- common.cancelled_orders: compensation fences. Once a service has compensated an order,
-- any late or duplicate forward action for that order is rejected (prevents the classic
-- saga race where a slow action commits after its own compensation already ran).
CREATE TABLE IF NOT EXISTS common.cancelled_orders (
    service VARCHAR(32) NOT NULL,
    order_id UUID NOT NULL,
    cancelled_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (service, order_id)
);
