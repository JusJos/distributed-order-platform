// Copyright (c) 2026 Distributed Order Processing Platform
#pragma once
#include <nlohmann/json.hpp>

namespace dopp::common { class PgClient; }

namespace dopp::notification {
class NotificationService {
public:
    explicit NotificationService(dopp::common::PgClient& db);
    nlohmann::json send(const nlohmann::json& request);
    nlohmann::json void_notification(const nlohmann::json& request);
private:
    dopp::common::PgClient& db_;
};
}
