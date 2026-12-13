// Copyright (c) 2026 Distributed Order Processing Platform
// Shared HTTP conventions for participant services + opt-in fault injection.
//
// Status contract (what the orchestrator relies on):
//   2xx  success
//   400  malformed request (not retried)
//   409  business rejection, e.g. insufficient stock (not retried -> compensate).
//        (409, not 422: Crow 1.2 has no 422 in its status table and silently sends 500.)
//   5xx  transient/internal failure (retried with backoff, then compensate)
#pragma once

#include <common/order_guard.hpp>
#include <crow.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <random>
#include <string>
#include <thread>

namespace dopp::common {

/// Runtime fault injection. Disabled unless CHAOS_ENABLED=1, so it can never fire in prod by accident.
class Chaos {
public:
    static Chaos& instance() { static Chaos c; return c; }

    bool enabled() const { return enabled_; }
    void set(double fail_rate, double reject_rate, int latency_ms, int fail_next = 0) {
        fail_rate_ = fail_rate; reject_rate_ = reject_rate; latency_ms_ = latency_ms; fail_next_ = fail_next;
    }
    nlohmann::json to_json() const {
        return {{"enabled", enabled_}, {"fail_rate", fail_rate_.load()},
                {"reject_rate", reject_rate_.load()}, {"latency_ms", latency_ms_.load()}, {"fail_next", fail_next_.load()},
                {"injected_failures", injected_fail_.load()}, {"injected_rejections", injected_reject_.load()}};
    }

    /// Returns 0 (proceed), 503 (inject transient failure) or 409 (inject business rejection).
    int roll() {
        if (!enabled_) return 0;
        for (int n = fail_next_.load(); n > 0;)   // deterministic: fail exactly the next N calls
            if (fail_next_.compare_exchange_weak(n, n - 1)) { ++injected_fail_; return 503; }
        if (int ms = latency_ms_.load(); ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        static thread_local std::mt19937 rng{std::random_device{}()};
        double r = std::uniform_real_distribution<double>(0.0, 1.0)(rng);
        if (r < fail_rate_.load()) { ++injected_fail_; return 503; }
        if (r < fail_rate_.load() + reject_rate_.load()) { ++injected_reject_; return 409; }
        return 0;
    }

private:
    Chaos() {
        auto env = [](const char* k, const char* d) { const char* v = std::getenv(k); return std::string(v ? v : d); };
        enabled_ = env("CHAOS_ENABLED", "0") == "1";
        fail_rate_ = std::stod(env("CHAOS_FAIL_RATE", "0"));
        reject_rate_ = std::stod(env("CHAOS_REJECT_RATE", "0"));
        latency_ms_ = std::stoi(env("CHAOS_LATENCY_MS", "0"));
    }
    bool enabled_ = false;
    std::atomic<double> fail_rate_{0}, reject_rate_{0};
    std::atomic<int> latency_ms_{0}, fail_next_{0};
    std::atomic<long long> injected_fail_{0}, injected_reject_{0};   // totals since start, for load-test reports
};

/// HTTP worker threads per service (each may hold one DB connection). Env HTTP_THREADS, default 8.
inline unsigned http_threads() {
    const char* v = std::getenv("HTTP_THREADS");
    return v ? static_cast<unsigned>(std::stoi(v)) : 8u;
}

inline crow::response json_reply(int code, const nlohmann::json& body) {
    crow::response r(code, body.dump());
    r.add_header("Content-Type", "application/json");
    return r;
}

/// Wraps a POST action: fault injection -> parse -> run -> map result to a status code.
/// A result containing "error" (or status "failed") is a business rejection -> 409.
template <typename F>
crow::response handle_action(const crow::request& req, F&& action, bool is_compensation = false) {
    if (int injected = Chaos::instance().roll()) {
        if (is_compensation) injected = 503;  // a rollback is never "rejected", only transiently unavailable
        spdlog::warn("chaos: injecting HTTP {} for {}", injected, req.url);
        return json_reply(injected, {{"status", "failed"}, {"error", "chaos: injected failure"}});
    }
    nlohmann::json body;
    try {
        body = nlohmann::json::parse(req.body);
    } catch (const std::exception& e) {
        return json_reply(400, {{"status", "failed"}, {"error", std::string("bad request: ") + e.what()}});
    }
    try {
        nlohmann::json res = action(body);
        bool rejected = res.contains("error") || res.value("status", "") == "failed";
        return json_reply(rejected ? 409 : 200, res);
    } catch (const BusinessError& e) {
        return json_reply(409, {{"status", "failed"}, {"error", e.what()}});
    } catch (const nlohmann::json::exception& e) {   // missing/mistyped field: caller bug, don't retry
        return json_reply(400, {{"status", "failed"}, {"error", std::string("bad request: ") + e.what()}});
    } catch (const std::exception& e) {              // DB/IO error: transient, orchestrator retries
        spdlog::error("{} failed: {}", req.url, e.what());
        return json_reply(500, {{"status", "failed"}, {"error", e.what()}});
    }
}

/// GET/POST /chaos to inspect or change fault injection at runtime (only when enabled).
template <typename App>
void register_chaos_routes(App& app) {
    CROW_ROUTE(app, "/chaos").methods(crow::HTTPMethod::GET, crow::HTTPMethod::POST)([](const crow::request& req) {
        auto& c = Chaos::instance();
        if (!c.enabled()) return json_reply(404, {{"error", "chaos disabled (set CHAOS_ENABLED=1)"}});
        if (req.method == crow::HTTPMethod::POST) {
            auto b = nlohmann::json::parse(req.body, nullptr, false);
            if (b.is_discarded()) return json_reply(400, {{"error", "invalid json"}});
            c.set(b.value("fail_rate", 0.0), b.value("reject_rate", 0.0), b.value("latency_ms", 0), b.value("fail_next", 0));
        }
        return json_reply(200, c.to_json());
    });
}

}  // namespace dopp::common
