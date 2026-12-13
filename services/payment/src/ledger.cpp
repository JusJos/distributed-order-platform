// Copyright (c) 2026 Distributed Order Processing Platform
#include "payment/ledger.hpp"
#include <common/pg_client.hpp>
#include <common/order_guard.hpp>
#include <common/uuid.hpp>
#include <pqxx/pqxx>
#include <stdexcept>
#include <random>

namespace dopp::payment {

Ledger::Ledger(dopp::common::PgClient& db) : db_(db) {}

void Ledger::validate_balance(const std::vector<LedgerEntry>& entries) {
    double debits = 0, credits = 0;
    for (const auto& e : entries) {
        if (e.entry_type == "DEBIT") debits += e.amount;
        else if (e.entry_type == "CREDIT") credits += e.amount;
    }
    if (std::abs(debits - credits) > 0.001) throw dopp::common::BusinessError("Debits and Credits must balance");
}

std::string Ledger::record_entry(const std::string& ref, const std::string& desc, const std::vector<LedgerEntry>& entries) {
    validate_balance(entries);
    pqxx::work tx(db_.connection());
    dopp::common::lock_order(tx, "payment", ref);
    if (dopp::common::is_fenced(tx, "payment", ref)) throw dopp::common::BusinessError("Order already refunded");
    // Idempotent by reference: a retried charge returns the journal already posted.
    auto existing = tx.exec_params("SELECT journal_entry_id FROM ledger.journal_entries WHERE reference_id = $1", ref);
    if (!existing.empty()) return existing[0][0].as<std::string>();
    std::string je_id = dopp::common::generate_uuid();
    tx.exec_params("INSERT INTO ledger.journal_entries (journal_entry_id, reference_id, description, status) VALUES ($1, $2, $3, 'POSTED')", je_id, ref, desc);
    for (const auto& e : entries) {
        std::string entry_id = dopp::common::generate_uuid();
        auto acc_res = tx.exec_params("SELECT account_id FROM ledger.accounts WHERE code = $1 OR account_id::text = $1 LIMIT 1", e.account_code);
        std::string acc_id = acc_res.empty() ? "a4000000-0000-0000-0000-000000000004" : acc_res[0]["account_id"].as<std::string>();

        tx.exec_params("INSERT INTO ledger.ledger_entries (entry_id, journal_entry_id, account_id, entry_type, amount) VALUES ($1, $2, $3, $4, $5)", entry_id, je_id, acc_id, e.entry_type, e.amount);
    }
    tx.commit();
    return je_id;
}

std::string Ledger::void_entry(const std::string& ref) {
    pqxx::work tx(db_.connection());
    dopp::common::lock_order(tx, "payment", ref);
    dopp::common::fence_order(tx, "payment", ref);   // a charge arriving after this is rejected
    auto res = tx.exec_params("SELECT journal_entry_id FROM ledger.journal_entries WHERE reference_id = $1 AND status = 'POSTED' FOR UPDATE", ref);
    if (res.empty()) { tx.commit(); return ""; }     // nothing to void: still commit the fence
    std::string old_je_id = res[0][0].as<std::string>();
    tx.exec_params("UPDATE ledger.journal_entries SET status = 'VOIDED' WHERE journal_entry_id = $1", old_je_id);
    
    auto lines = tx.exec_params("SELECT account_id, entry_type, amount FROM ledger.ledger_entries WHERE journal_entry_id = $1", old_je_id);
    std::string new_je_id = dopp::common::generate_uuid();
    tx.exec_params("INSERT INTO ledger.journal_entries (journal_entry_id, reference_id, description, status) VALUES ($1, $2, $3, 'POSTED')", new_je_id, ref + "-VOID", "VOID of " + ref);
    
    for (const auto& l : lines) {
        std::string entry_id = dopp::common::generate_uuid();
        std::string rev_type = l["entry_type"].as<std::string>() == "DEBIT" ? "CREDIT" : "DEBIT";
        tx.exec_params("INSERT INTO ledger.ledger_entries (entry_id, journal_entry_id, account_id, entry_type, amount) VALUES ($1, $2, $3, $4, $5)", entry_id, new_je_id, l["account_id"].as<std::string>(), rev_type, l["amount"].as<std::string>());  // exact NUMERIC, no float rounding
    }
    tx.commit();
    return new_je_id;
}

double Ledger::get_balance(const std::string& account_code) {
    pqxx::read_transaction tx(db_.connection());
    auto res = tx.exec_params(
        "SELECT COALESCE(SUM(CASE WHEN entry_type='DEBIT' THEN amount ELSE 0 END) - SUM(CASE WHEN entry_type='CREDIT' THEN amount ELSE 0 END), 0.0) "
        "FROM ledger.ledger_entries l JOIN ledger.accounts a ON l.account_id = a.account_id WHERE a.code = $1 OR a.account_id::text = $1", account_code);
    return res[0][0].is_null() ? 0.0 : res[0][0].as<double>();
}

nlohmann::json Ledger::get_recent_entries(int limit) {
    return nlohmann::json::array();
}

} // namespace dopp::payment
