// Copyright (c) 2026 Distributed Order Processing Platform
#include <cstdlib>
#include "inventory/inventory_service.hpp"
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
    config.service_name = "inventory-service";
    if (!std::getenv("SERVICE_PORT")) config.port = 8081;   // default port; SERVICE_PORT overrides

    dopp::common::init_logger(config.service_name, config.log_level);

    spdlog::info("Starting Inventory Service on port {}", config.port);

    std::unique_ptr<dopp::common::PgClient> db;
    try {
        db = std::make_unique<dopp::common::PgClient>(config.build_pg_connection_string());
    } catch (const std::exception& e) {
        spdlog::critical("Failed to connect to PostgreSQL: {}", e.what());
        return 1;
    }

    dopp::inventory::InventoryService service(*db);
    crow::SimpleApp app;
    dopp::common::register_chaos_routes(app);

    CROW_ROUTE(app, "/inventory/reserve").methods(crow::HTTPMethod::POST)([&service](const crow::request& req) {
        return dopp::common::handle_action(req, [&](const nlohmann::json& b) { return service.reserve(b); });
    });

    CROW_ROUTE(app, "/inventory/release").methods(crow::HTTPMethod::POST)([&service](const crow::request& req) {
        return dopp::common::handle_action(req, [&](const nlohmann::json& b) { return service.release(b); }, true);
    });

    CROW_ROUTE(app, "/inventory/products").methods(crow::HTTPMethod::GET)([&service]() {
        auto j = service.list_products();
        crow::response response(j.is_object() && j.contains("error") ? 500 : 200, j.dump());
        response.add_header("Content-Type", "application/json");
        return response;
    });

    CROW_ROUTE(app, "/inventory/stock/<string>").methods(crow::HTTPMethod::GET)([&service](const std::string& id) {
        auto j = service.get_stock(id);
        crow::response response(!j.contains("error") ? 200 : j["error"] == "Not found" ? 404 : 400, j.dump());
        response.add_header("Content-Type", "application/json");
        return response;
    });

    CROW_ROUTE(app, "/health").methods(crow::HTTPMethod::GET)([]() {
        crow::response response(nlohmann::json{{"status", "healthy"}}.dump());
        response.add_header("Content-Type", "application/json");
        return response;
    });

    try {
        std::cout << "Inventory Service listening on port " << config.port << std::endl;
        app.bindaddr("0.0.0.0").port(config.port).concurrency(dopp::common::http_threads()).run();
    } catch (const std::exception& e) {
        std::cerr << "Crow server exception: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
