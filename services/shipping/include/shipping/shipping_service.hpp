// Copyright (c) 2026 Distributed Order Processing Platform
#pragma once
#include <nlohmann/json.hpp>
#include <string>

namespace dopp::common { class PgClient; }

namespace dopp::shipping {
class ShippingService {
public:
    explicit ShippingService(dopp::common::PgClient& db);
    nlohmann::json schedule(const nlohmann::json& request);
    nlohmann::json cancel(const nlohmann::json& request);
    nlohmann::json track(const std::string& shipment_id);
private:
    dopp::common::PgClient& db_;
    std::string generate_tracking_number();
};
}
