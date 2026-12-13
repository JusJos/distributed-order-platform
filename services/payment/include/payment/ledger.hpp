// Copyright (c) 2026 Distributed Order Processing Platform
#pragma once
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace dopp::common { class PgClient; }

namespace dopp::payment {
struct LedgerEntry {
    std::string account_code;
    std::string entry_type; // "DEBIT" or "CREDIT"
    double amount;
};

class Ledger {
public:
    explicit Ledger(dopp::common::PgClient& db);
    std::string record_entry(const std::string& reference_id, const std::string& description, const std::vector<LedgerEntry>& entries);
    std::string void_entry(const std::string& reference_id);
    double get_balance(const std::string& account_code);
    nlohmann::json get_recent_entries(int limit = 20);
private:
    dopp::common::PgClient& db_;
    void validate_balance(const std::vector<LedgerEntry>& entries);
};
}
