// Copyright (c) 2026 Distributed Order Processing Platform
#include "shipping/shipping_service.hpp"
#include <common/pg_client.hpp>
#include <common/order_guard.hpp>
#include <common/uuid.hpp>
#include <pqxx/pqxx>
#include <random>

namespace dopp::shipping {

ShippingService::ShippingService(dopp::common::PgClient& db) : db_(db) {}

std::string ShippingService::generate_tracking_number() {
    const char chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::string res = "DOPP-";
    for (int i=0; i<8; ++i) res += chars[std::rand() % 36];
    return res;
}

// Idempotent per order (shipments.order_id is UNIQUE): a retry returns the existing shipment.
nlohmann::json ShippingService::schedule(const nlohmann::json& request) {
    std::string order_id = request.at("order_id").get<std::string>();
    pqxx::work tx(db_.connection());
    dopp::common::lock_order(tx, "shipping", order_id);
    if (dopp::common::is_fenced(tx, "shipping", order_id)) throw dopp::common::BusinessError("Order already cancelled");

    auto existing = tx.exec_params("SELECT shipment_id, tracking_number FROM shipping.shipments WHERE order_id = $1", order_id);
    if (!existing.empty()) {
        return {{"shipment_id", existing[0][0].as<std::string>()}, {"tracking_number", existing[0][1].as<std::string>()},
                {"status", "scheduled"}, {"replayed", true}};
    }

    std::string tn = generate_tracking_number();
    std::string sid = dopp::common::generate_uuid();
    std::string recipient = request.value("customer_id", "Default Customer");
    nlohmann::json address = {{"street", "123 Main St"}, {"city", "Seattle"}, {"country", "US"}};
    tx.exec_params("INSERT INTO shipping.shipments (shipment_id, order_id, tracking_number, status, recipient_name, shipping_address) VALUES ($1, $2, $3, 'CREATED', $4, $5::jsonb)", sid, order_id, tn, recipient, address.dump());
    tx.exec_params("INSERT INTO shipping.shipment_tracking_events (event_id, shipment_id, status, event_timestamp) VALUES ($1, $2, 'CREATED', NOW())", dopp::common::generate_uuid(), sid);
    tx.commit();
    return {{"shipment_id", sid}, {"tracking_number", tn}, {"status", "scheduled"}};
}

// Compensation: fence, then cancel if a shipment exists. No shipment is success (nothing to undo).
nlohmann::json ShippingService::cancel(const nlohmann::json& request) {
    std::string order_id = request.at("order_id").get<std::string>();
    pqxx::work tx(db_.connection());
    dopp::common::lock_order(tx, "shipping", order_id);
    dopp::common::fence_order(tx, "shipping", order_id);
    auto res = tx.exec_params("SELECT shipment_id FROM shipping.shipments WHERE order_id = $1 AND status <> 'CANCELLED'", order_id);
    if (!res.empty()) {
        std::string sid = res[0][0].as<std::string>();
        tx.exec_params("UPDATE shipping.shipments SET status = 'CANCELLED' WHERE shipment_id = $1", sid);
        tx.exec_params("INSERT INTO shipping.shipment_tracking_events (event_id, shipment_id, status, event_timestamp) VALUES ($1, $2, 'CANCELLED', NOW())", dopp::common::generate_uuid(), sid);
    }
    tx.commit();
    return {{"status", "cancelled"}, {"noop", res.empty()}};
}

nlohmann::json ShippingService::track(const std::string& shipment_id) {
    try {
        pqxx::read_transaction tx(db_.connection());
        auto res = tx.exec_params("SELECT tracking_number, status FROM shipping.shipments WHERE id = $1", shipment_id);
        if (res.empty()) return {{"error", "Not found"}};
        return {{"shipment_id", shipment_id}, {"tracking_number", res[0]["tracking_number"].as<std::string>()}, {"status", res[0]["status"].as<std::string>()}};
    } catch (const std::exception& e) { return {{"error", e.what()}}; }
}

} // namespace dopp::shipping
