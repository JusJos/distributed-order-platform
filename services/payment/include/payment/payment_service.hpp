// Copyright (c) 2026 Distributed Order Processing Platform
#pragma once
#include <nlohmann/json.hpp>
#include "payment/ledger.hpp"

namespace dopp::payment {
class PaymentService {
public:
    PaymentService(dopp::common::PgClient& db, Ledger& ledger);
    nlohmann::json charge(const nlohmann::json& request);
    nlohmann::json refund(const nlohmann::json& request);
    nlohmann::json get_balance(const std::string& account_code);
private:
    dopp::common::PgClient& db_;
    Ledger& ledger_;
};
}
