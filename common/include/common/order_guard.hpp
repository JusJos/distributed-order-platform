// Copyright (c) 2026 Distributed Order Processing Platform
// Per-order concurrency control used by every participant service.
//
// Saga steps are delivered at-least-once (retries, crash recovery), so every action and
// compensation must be idempotent per order_id. Three tools make that safe:
//   lock_order()   serializes all work on one order inside a service (transaction-scoped
//                  advisory lock), so a duplicate request can't race the original.
//   fence_order()  written by a compensation: "this order is cancelled here".
//   is_fenced()    checked by forward actions: a late action after its compensation is rejected,
//                  instead of leaking stock or money.
#pragma once

#include <pqxx/pqxx>
#include <stdexcept>
#include <string>

namespace dopp::common {

/// A business-rule rejection (insufficient stock, order cancelled...). Mapped to HTTP 409:
/// not retried, the saga compensates. Anything else is treated as transient (HTTP 500, retried).
struct BusinessError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline void lock_order(pqxx::work& tx, const std::string& service, const std::string& order_id) {
    tx.exec_params("SELECT pg_advisory_xact_lock(hashtext($1))", service + ":" + order_id);
}

inline bool is_fenced(pqxx::work& tx, const std::string& service, const std::string& order_id) {
    return !tx.exec_params("SELECT 1 FROM common.cancelled_orders WHERE service = $1 AND order_id = $2",
                           service, order_id).empty();
}

inline void fence_order(pqxx::work& tx, const std::string& service, const std::string& order_id) {
    tx.exec_params("INSERT INTO common.cancelled_orders (service, order_id) VALUES ($1, $2) "
                   "ON CONFLICT DO NOTHING", service, order_id);
}

}  // namespace dopp::common
