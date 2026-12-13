// Copyright (c) 2026 Distributed Order Processing Platform
#pragma once
#include <nlohmann/json.hpp>
#include <string>

namespace dopp::common { class PgClient; }

namespace dopp::inventory {
class InventoryService {
public:
    explicit InventoryService(dopp::common::PgClient& db);
    nlohmann::json reserve(const nlohmann::json& request);
    nlohmann::json release(const nlohmann::json& request);
    nlohmann::json list_products();
    nlohmann::json get_stock(const std::string& product_id);
private:
    dopp::common::PgClient& db_;
};
}
