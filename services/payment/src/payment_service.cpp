// Copyright (c) 2026 Distributed Order Processing Platform
#include "payment/payment_service.hpp"
#include <common/order_guard.hpp>

namespace dopp::payment {
PaymentService::PaymentService(dopp::common::PgClient& db, Ledger& ledger) : db_(db), ledger_(ledger) {}

nlohmann::json PaymentService::charge(const nlohmann::json& request) {
    std::string order_id = request.at("order_id").get<std::string>();
    double amount = request.value("amount", 2499.00);
    std::string customer_id = request.at("customer_id").get<std::string>();
    if (amount <= 0) throw dopp::common::BusinessError("Amount must be positive");

    // Ledger::record_entry is idempotent per order_id and rejects a charge after its refund.
    std::string pid = ledger_.record_entry(order_id, "Charge for order " + order_id, {
        {customer_id, "CREDIT", amount},
        {"sales_revenue", "DEBIT", amount}
    });
    return {{"payment_id", pid}, {"status", "charged"}};
}

nlohmann::json PaymentService::refund(const nlohmann::json& request) {
    std::string order_id = request.at("order_id").get<std::string>();
    std::string void_id = ledger_.void_entry(order_id);
    return {{"status", "refunded"}, {"noop", void_id.empty()}};
}

nlohmann::json PaymentService::get_balance(const std::string& account_code) {
    return {{"account", account_code}, {"balance", ledger_.get_balance(account_code)}};
}
}
