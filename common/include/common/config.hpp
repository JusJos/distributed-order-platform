#pragma once
// ====================================================================================
// Config — 12-Factor App Configuration Management
// ====================================================================================
// Following the 12-Factor App methodology (https://12factor.net/config), all
// configuration is read from ENVIRONMENT VARIABLES, not config files.
//
// WHY environment variables?
//   1. They vary between deploys (dev, staging, prod) without code changes
//   2. They can't be accidentally checked into git (unlike config.json)
//   3. They're language-agnostic — same approach works in C++, Python, Java
//   4. Kubernetes and Docker natively support injecting env vars
//
// INTERVIEW TIP: The 12-Factor App is a methodology for building modern,
// cloud-native applications. Knowing it shows you understand DevOps principles.
// The 12 factors are: Codebase, Dependencies, Config, Backing Services, Build/Release/Run,
// Processes, Port Binding, Concurrency, Disposability, Dev/Prod Parity, Logs, Admin Processes.
// ====================================================================================

#include <string>
#include <cstdlib>
#include <spdlog/spdlog.h>

namespace dopp::common {

/// Configuration for a microservice, populated from environment variables.
/// Each service reads its own config at startup.
struct ServiceConfig {
    std::string service_name = "unknown-service";
    std::string host = "0.0.0.0";
    int port = 8080;

    // PostgreSQL connection parameters
    std::string db_host = "127.0.0.1";
    int db_port = 5432;
    std::string db_name = "order_platform";
    std::string db_user = "postgres";
    std::string db_password = "dopp_dev";  // local dev default only; override with DB_PASSWORD

    // Redis connection parameters
    std::string redis_host = "127.0.0.1";   // not "localhost": IPv6 ::1 is tried first on Windows
    int redis_port = 6379;

    // Service discovery — URLs of other services
    // In Kubernetes, these resolve via DNS (e.g., "inventory-service" resolves to the pod IP)
    std::string inventory_service_url = "http://127.0.0.1:8081";
    std::string payment_service_url   = "http://127.0.0.1:8082";
    std::string shipping_service_url  = "http://127.0.0.1:8083";
    std::string notification_service_url = "http://127.0.0.1:8084";

    // Logging
    std::string log_level = "info";

    /// Build a PostgreSQL connection string from individual parameters.
    /// Format: "host=localhost port=5432 dbname=order_platform user=dopp password=dopp_dev"
    /// libpqxx uses this format to establish connections.
    std::string build_pg_connection_string() const {
        return "host=" + db_host +
               " port=" + std::to_string(db_port) +
               " dbname=" + db_name +
               " user=" + db_user +
               " password=" + db_password;
    }

    /// Build a Redis connection URI.
    /// Format: "tcp://localhost:6379"
    std::string build_redis_uri() const {
        return "tcp://" + redis_host + ":" + std::to_string(redis_port);
    }

    /// Load configuration from environment variables with sensible defaults.
    /// This is the primary way services get their configuration.
    ///
    /// DESIGN PATTERN: Factory Method
    /// Instead of exposing the constructor, we provide a static method that
    /// handles all the initialization logic. This makes the creation process
    /// clearer and allows for validation.
    static ServiceConfig from_env() {
        ServiceConfig config;

        // Helper lambda to read env vars with a default value
        // LEARNING NOTE: This lambda captures nothing (stateless) and could
        // be a free function, but keeping it local improves readability.
        auto get_env = [](const char* name, const std::string& default_val) -> std::string {
            const char* val = std::getenv(name);
            return val ? std::string(val) : default_val;
        };

        auto get_env_int = [&get_env](const char* name, int default_val) -> int {
            std::string val = get_env(name, std::to_string(default_val));
            try { return std::stoi(val); }
            catch (...) { return default_val; }
        };

        config.service_name = get_env("SERVICE_NAME", config.service_name);
        config.host = get_env("SERVICE_HOST", config.host);
        config.port = get_env_int("SERVICE_PORT", config.port);

        config.db_host     = get_env("DB_HOST", config.db_host);
        config.db_port     = get_env_int("DB_PORT", config.db_port);
        config.db_name     = get_env("DB_NAME", config.db_name);
        config.db_user     = get_env("DB_USER", config.db_user);
        config.db_password = get_env("DB_PASSWORD", config.db_password);

        config.redis_host = get_env("REDIS_HOST", config.redis_host);
        config.redis_port = get_env_int("REDIS_PORT", config.redis_port);

        config.inventory_service_url    = get_env("INVENTORY_SERVICE_URL", config.inventory_service_url);
        config.payment_service_url      = get_env("PAYMENT_SERVICE_URL", config.payment_service_url);
        config.shipping_service_url     = get_env("SHIPPING_SERVICE_URL", config.shipping_service_url);
        config.notification_service_url = get_env("NOTIFICATION_SERVICE_URL", config.notification_service_url);

        config.log_level = get_env("LOG_LEVEL", config.log_level);

        return config;
    }
};

} // namespace dopp::common
