// Copyright (c) 2026 Distributed Order Processing Platform
#include "notification/notification_service.hpp"
#include <spdlog/spdlog.h>
#include <random>

namespace dopp::common { class PgClient {}; }

namespace dopp::notification {
NotificationService::NotificationService(dopp::common::PgClient& db) : db_(db) {}

nlohmann::json NotificationService::send(const nlohmann::json& request) {
    std::string order_id = request.value("order_id", "unknown");
    std::string type = request.value("type", "UNKNOWN");
    spdlog::info("Sending notification for order {}: [{}]", order_id, type);
    return {{"notification_id", "NOTIF-" + std::to_string(std::rand())}, {"status", "sent"}};
}

nlohmann::json NotificationService::void_notification(const nlohmann::json& request) {
    spdlog::info("Void notification requested for {}", request.dump());
    return {{"status", "acknowledged"}};
}
}
