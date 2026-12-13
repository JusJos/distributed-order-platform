// ====================================================================================
// Saga Engine — Main Entry Point
// ====================================================================================

#include <crow.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <common/config.hpp>
#include <common/service_http.hpp>
#include <common/logger.hpp>
#include <common/pg_client.hpp>
#include <common/redis_client.hpp>

#include <saga/event_store.hpp>
#include <saga/saga_registry.hpp>
#include <saga/saga_orchestrator.hpp>
#include <saga/definitions/place_order_saga.hpp>
#include <algorithm>
#include <cstdlib>

#ifdef _WIN32
#include <winsock2.h>
#endif

int main() {
#ifdef _WIN32
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
    auto config = dopp::common::ServiceConfig::from_env();
    config.service_name = "saga-engine";
    if (!std::getenv("SERVICE_PORT")) config.port = 8080;   // default port; SERVICE_PORT overrides

    dopp::common::init_logger(config.service_name, config.log_level);

    spdlog::info("====================================");
    spdlog::info(" Distributed Order Processing Platform");
    spdlog::info(" Saga Engine v1.0.0");
    spdlog::info("====================================");

    std::unique_ptr<dopp::common::PgClient> db;
    std::unique_ptr<dopp::common::RedisClient> redis;

    try {
        db = std::make_unique<dopp::common::PgClient>(config.build_pg_connection_string());
        redis = std::make_unique<dopp::common::RedisClient>(config.build_redis_uri());
    } catch (const std::exception& e) {
        std::cerr << "CRITICAL INIT ERROR: " << e.what() << std::endl;
        spdlog::critical("Initialization failed: {}", e.what());
        return 1;
    }

    dopp::saga::EventStore event_store(*db);
    dopp::saga::SagaOrchestrator orchestrator(*db, *redis, event_store);

    auto place_order_saga = dopp::saga::definitions::create_place_order_saga(config);
    orchestrator.register_definition(place_order_saga);
    const char* workers_env = std::getenv("SAGA_WORKERS");
    try {
        orchestrator.start_workers(workers_env && *workers_env ? std::max(1, std::atoi(workers_env)) : 4);
    } catch (const std::exception& e) {
        spdlog::critical("Cannot start workers: {}", e.what());
        return 1;
    }

    crow::SimpleApp app;

    // POST /api/v1/orders - Create and execute new order saga (supports CORS)
    CROW_ROUTE(app, "/api/v1/orders").methods(crow::HTTPMethod::OPTIONS, crow::HTTPMethod::POST)
    ([&orchestrator](const crow::request& req) {
        auto reply = [](int code, const nlohmann::json& body) {
            crow::response res(code, body.dump());
            res.set_header("Access-Control-Allow-Origin", "*");
            res.set_header("Access-Control-Expose-Headers", "Location, Idempotent-Replayed");
            res.set_header("Content-Type", "application/json");
            return res;
        };
        if (req.method == crow::HTTPMethod::OPTIONS) {
            crow::response res(200);
            res.set_header("Access-Control-Allow-Origin", "*");
            res.set_header("Access-Control-Allow-Methods", "POST, GET, OPTIONS");
            res.set_header("Access-Control-Allow-Headers", "Content-Type, Authorization, Idempotency-Key");
            return res;
        }
        nlohmann::json body = nlohmann::json::parse(req.body, nullptr, false);
        if (body.is_discarded() || !body.is_object()) return reply(400, {{"error", "body must be a JSON object"}});
        std::string key = req.get_header_value("Idempotency-Key");
        if (key.size() > 255) return reply(400, {{"error", "Idempotency-Key too long"}});

        try {
            // Accepted, not executed: the saga runs on a worker. Poll the Location for the outcome.
            auto submitted = orchestrator.submit_saga("place_order", body, key);
            std::string location = "/api/v1/orders/" + submitted.saga_id;
            if (submitted.replayed) {
                auto current = orchestrator.get_saga(submitted.saga_id);
                auto res = reply(200, current ? current->to_json() : nlohmann::json{{"saga_id", submitted.saga_id}});
                res.set_header("Idempotent-Replayed", "true");
                res.set_header("Location", location);
                return res;
            }
            auto res = reply(202, {{"saga_id", submitted.saga_id}, {"status", "STARTED"}, {"status_url", location}});
            res.set_header("Location", location);
            return res;
        } catch (const dopp::saga::IdempotencyConflict& e) {
            return reply(409, {{"error", e.what()}});
        } catch (const std::exception& e) {
            return reply(500, {{"error", e.what()}});
        }
    });

    // GET /api/v1/orders/<string> - Get saga instance status
    CROW_ROUTE(app, "/api/v1/orders/<string>")
    ([&orchestrator](const std::string& saga_id) {
        auto saga_inst = orchestrator.get_saga(saga_id);
        if (!saga_inst) {
            crow::response res(404, R"({"error":"Saga not found"})");
            res.set_header("Content-Type", "application/json");
            return res;
        }
        crow::response res(200, saga_inst->to_json().dump());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // GET /api/v1/orders - List sagas
    CROW_ROUTE(app, "/api/v1/orders")
    ([&orchestrator](const crow::request& req) {
        std::string status = req.url_params.get("status") ? req.url_params.get("status") : "";
        int limit = req.url_params.get("limit") ? std::stoi(req.url_params.get("limit")) : 20;
        int offset = req.url_params.get("offset") ? std::stoi(req.url_params.get("offset")) : 0;

        auto sagas = orchestrator.list_sagas(status, limit, offset);
        nlohmann::json result = nlohmann::json::array();
        for (const auto& s : sagas) result.push_back(s.to_json());

        crow::response res(200, result.dump());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // GET /api/v1/events/<string> - Get saga event history
    CROW_ROUTE(app, "/api/v1/events/<string>")
    ([&event_store](const std::string& saga_id) {
        auto events = event_store.get_events_for_saga(saga_id);
        nlohmann::json result = nlohmann::json::array();
        for (const auto& e : events) result.push_back(e.to_json());

        crow::response res(200, result.dump());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // GET /api/v1/dashboard/summary
    CROW_ROUTE(app, "/api/v1/dashboard/summary")
    ([&orchestrator]() {
        crow::response res(200, orchestrator.get_summary().dump());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // GET /api/v1/dashboard/recent
    CROW_ROUTE(app, "/api/v1/dashboard/recent")
    ([&event_store]() {
        auto events = event_store.get_recent_events(20);
        nlohmann::json result = nlohmann::json::array();
        for (const auto& e : events) result.push_back(e.to_json());

        crow::response res(200, result.dump());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    // Health / readiness endpoints
    // GET /api/v1/engines - every engine sharing this database, with liveness and leased sagas
    CROW_ROUTE(app, "/api/v1/engines")
    ([&orchestrator]() {
        crow::response res(200, orchestrator.list_engines().dump());
        res.set_header("Content-Type", "application/json");
        res.set_header("Access-Control-Allow-Origin", "*");
        return res;
    });

    CROW_ROUTE(app, "/health")([&orchestrator]() {
        crow::response res(200, nlohmann::json{{"status", "healthy"}, {"engine_id", orchestrator.engine_id()}}.dump());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    CROW_ROUTE(app, "/ready")
    ([&db, &redis]() {
        bool db_ok = db && db->is_connected();
        bool redis_ok = redis && redis->ping();
        nlohmann::json health = {{"database", db_ok}, {"redis", redis_ok}};
        int status = (db_ok && redis_ok) ? 200 : 503;

        crow::response res(status, health.dump());
        res.set_header("Content-Type", "application/json");
        return res;
    });

    spdlog::info("Starting Saga Engine HTTP server on port {}", config.port);
    app.bindaddr("0.0.0.0").port(config.port).concurrency(dopp::common::http_threads()).run();
    orchestrator.stop_workers();   // SIGINT/SIGTERM: finish in-flight sagas, hand back leases, deregister
    spdlog::default_logger()->flush();

    return 0;
}
