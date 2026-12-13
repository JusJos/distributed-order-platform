// Copyright (c) 2026 Distributed Order Processing Platform
#include <cstdlib>
#include "shipping/shipping_service.hpp"
#include <common/config.hpp>
#include <common/service_http.hpp>
#include <common/logger.hpp>
#include <common/pg_client.hpp>
#include <crow.h>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#include <winsock2.h>
#endif

int main() {
#ifdef _WIN32
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
    auto config = dopp::common::ServiceConfig::from_env();
    config.service_name = "shipping-service";
    if (!std::getenv("SERVICE_PORT")) config.port = 8083;   // default port; SERVICE_PORT overrides

    dopp::common::init_logger(config.service_name, config.log_level);

    spdlog::info("Starting Shipping Service on port {}", config.port);

    std::unique_ptr<dopp::common::PgClient> db;
    try {
        db = std::make_unique<dopp::common::PgClient>(config.build_pg_connection_string());
    } catch (const std::exception& e) {
        spdlog::critical("Failed to connect to PostgreSQL: {}", e.what());
        return 1;
    }

    dopp::shipping::ShippingService service(*db);
    crow::SimpleApp app;
    dopp::common::register_chaos_routes(app);

    CROW_ROUTE(app, "/shipping/schedule").methods(crow::HTTPMethod::POST)([&service](const crow::request& req) {
        return dopp::common::handle_action(req, [&](const nlohmann::json& b) { return service.schedule(b); });
    });

    CROW_ROUTE(app, "/shipping/cancel").methods(crow::HTTPMethod::POST)([&service](const crow::request& req) {
        return dopp::common::handle_action(req, [&](const nlohmann::json& b) { return service.cancel(b); }, true);
    });

    CROW_ROUTE(app, "/shipping/track/<string>").methods(crow::HTTPMethod::GET)([&service](const std::string& id) {
        auto res = service.track(id);
        crow::response response(res.dump());
        response.add_header("Content-Type", "application/json");
        return response;
    });

    CROW_ROUTE(app, "/health").methods(crow::HTTPMethod::GET)([]() {
        crow::response response(nlohmann::json{{"status", "healthy"}}.dump());
        response.add_header("Content-Type", "application/json");
        return response;
    });

    app.bindaddr("0.0.0.0").port(config.port).concurrency(dopp::common::http_threads()).run();
    return 0;
}
