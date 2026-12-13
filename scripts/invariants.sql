-- Business invariants. Every row must report 0 violations, no matter how many
-- sagas ran or which failures were injected. Used by verify_saga.ps1 and the load test.
SELECT 'ledger_unbalanced_journals' AS invariant, count(*) AS violations FROM (
    SELECT journal_entry_id FROM ledger.ledger_entries GROUP BY journal_entry_id
    HAVING sum(CASE WHEN entry_type = 'DEBIT'  THEN amount ELSE 0 END)
        <> sum(CASE WHEN entry_type = 'CREDIT' THEN amount ELSE 0 END)) x
UNION ALL
SELECT 'oversold_stock', count(*) FROM inventory.stock_items
 WHERE quantity_reserved > quantity_on_hand
UNION ALL
SELECT 'reserved_counter_drift', count(*) FROM inventory.stock_items s
 WHERE s.quantity_reserved <> COALESCE((SELECT sum(r.quantity) FROM inventory.stock_reservations r
                                         WHERE r.product_id = s.product_id
                                           AND r.status IN ('PENDING', 'CONFIRMED')), 0)
UNION ALL
SELECT 'compensated_but_stock_held', count(*) FROM saga.saga_instances i
  JOIN inventory.stock_reservations r ON r.order_id = i.saga_id
 WHERE i.status = 'COMPENSATED' AND r.status IN ('PENDING', 'CONFIRMED')
UNION ALL
SELECT 'compensated_but_charged', count(*) FROM saga.saga_instances i
  JOIN ledger.journal_entries j ON j.reference_id = i.saga_id::text
 WHERE i.status = 'COMPENSATED' AND j.status = 'POSTED'
UNION ALL
SELECT 'compensated_but_shipping', count(*) FROM saga.saga_instances i
  JOIN shipping.shipments s ON s.order_id = i.saga_id
 WHERE i.status = 'COMPENSATED' AND s.status <> 'CANCELLED'
UNION ALL
SELECT 'completed_but_not_charged', count(*) FROM saga.saga_instances i
 WHERE i.status = 'COMPLETED' AND NOT EXISTS (
       SELECT 1 FROM ledger.journal_entries j WHERE j.reference_id = i.saga_id::text AND j.status = 'POSTED')
UNION ALL
SELECT 'stuck_sagas', count(*) FROM saga.saga_instances
 WHERE status IN ('STARTED', 'RUNNING', 'COMPENSATING') AND updated_at < now() - interval '1 minute';
