// Copyright (c) 2026 Distributed Order Processing Platform
#include "inventory/inventory_service.hpp"
#include <common/pg_client.hpp>
#include <common/order_guard.hpp>
#include <common/uuid.hpp>
#include <spdlog/spdlog.h>
#include <pqxx/pqxx>
#include <random>

namespace dopp::inventory {

InventoryService::InventoryService(dopp::common::PgClient& db) : db_(db) {}

// Idempotent per order: a retry returns the existing reservation; a late retry after
// release (fenced) is rejected. Business rejections throw BusinessError (HTTP 409);
// DB errors propagate as HTTP 500 so the orchestrator retries them.
nlohmann::json InventoryService::reserve(const nlohmann::json& request) {
    using dopp::common::BusinessError;
    std::string order_id = request.at("order_id").get<std::string>();
    auto items = request.at("items");
    pqxx::work tx(db_.connection());
    dopp::common::lock_order(tx, "inventory", order_id);
    if (dopp::common::is_fenced(tx, "inventory", order_id)) throw BusinessError("Order already cancelled");

    std::vector<std::string> reservation_ids;
    auto existing = tx.exec_params("SELECT reservation_id FROM inventory.stock_reservations WHERE order_id = $1 AND status = 'PENDING'", order_id);
    if (!existing.empty()) {
        for (const auto& r : existing) reservation_ids.push_back(r[0].as<std::string>());
        return {{"reservation_ids", reservation_ids}, {"order_id", order_id}, {"status", "reserved"}, {"replayed", true}};
    }

    for (const auto& item : items) {
        std::string product_id = item.at("product_id").get<std::string>();
        int quantity = item.at("quantity").get<int>();
        if (quantity <= 0) throw BusinessError("Quantity must be positive");

        auto res = tx.exec_params("SELECT quantity_on_hand, quantity_reserved FROM inventory.stock_items WHERE product_id = $1 FOR UPDATE", product_id);
        if (res.empty()) throw BusinessError("Product not found");
        if (res[0]["quantity_on_hand"].as<int>() - res[0]["quantity_reserved"].as<int>() < quantity) throw BusinessError("Insufficient stock");

        tx.exec_params("UPDATE inventory.stock_items SET quantity_reserved = quantity_reserved + $1 WHERE product_id = $2", quantity, product_id);
        std::string res_id = dopp::common::generate_uuid();
        tx.exec_params("INSERT INTO inventory.stock_reservations (reservation_id, order_id, product_id, quantity, status, expires_at) VALUES ($1, $2, $3, $4, 'PENDING', NOW() + INTERVAL '15 minutes')", res_id, order_id, product_id, quantity);
        reservation_ids.push_back(res_id);
    }
    tx.commit();
    return {{"reservation_ids", reservation_ids}, {"order_id", order_id}, {"status", "reserved"}};
}

// Compensation: fence first, then undo whatever is still held. Safe to repeat.
nlohmann::json InventoryService::release(const nlohmann::json& request) {
    std::string order_id = request.at("order_id").get<std::string>();
    pqxx::work tx(db_.connection());
    dopp::common::lock_order(tx, "inventory", order_id);
    dopp::common::fence_order(tx, "inventory", order_id);
    auto res = tx.exec_params("SELECT product_id, quantity FROM inventory.stock_reservations WHERE order_id = $1 AND status = 'PENDING' FOR UPDATE", order_id);
    for (const auto& row : res) {
        tx.exec_params("UPDATE inventory.stock_items SET quantity_reserved = quantity_reserved - $1 WHERE product_id = $2", row["quantity"].as<int>(), row["product_id"].as<std::string>());
    }
    tx.exec_params("UPDATE inventory.stock_reservations SET status = 'CANCELLED' WHERE order_id = $1 AND status = 'PENDING'", order_id);
    tx.commit();
    return {{"order_id", order_id}, {"status", "released"}, {"released_lines", res.size()}};
}

nlohmann::json InventoryService::list_products() {
    try {
        pqxx::read_transaction tx(db_.connection());
        auto res = tx.exec("SELECT product_id, name, unit_price FROM inventory.products WHERE is_active = true ORDER BY name");
        nlohmann::json products = nlohmann::json::array();
        for (const auto& row : res) {
            products.push_back({{"product_id", row["product_id"].as<std::string>()}, {"name", row["name"].as<std::string>()},
                                {"unit_price", row["unit_price"].as<double>()}});
        }
        return products;
    } catch (const std::exception& e) { return {{"error", e.what()}}; }
}

nlohmann::json InventoryService::get_stock(const std::string& product_id) {
    try {
        pqxx::read_transaction tx(db_.connection());
        auto res = tx.exec_params("SELECT p.name, s.quantity_on_hand, s.quantity_reserved FROM inventory.products p JOIN inventory.stock_items s ON p.product_id = s.product_id WHERE p.product_id = $1::uuid", product_id);
        if (res.empty()) return {{"error", "Not found"}};
        return {{"product_id", product_id}, {"available", res[0]["quantity_on_hand"].as<int>() - res[0]["quantity_reserved"].as<int>()}};
    } catch (const std::exception& e) { return {{"error", e.what()}}; }
}

} // namespace dopp::inventory
