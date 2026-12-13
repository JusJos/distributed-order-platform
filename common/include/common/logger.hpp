#pragma once
// ====================================================================================
// Logger — Centralized logging setup for all DOPP services
// ====================================================================================
// Uses spdlog (https://github.com/gabime/spdlog), one of the fastest C++ logging
// libraries. It supports:
//   - Formatted output using {fmt} syntax: spdlog::info("Order {} created", id);
//   - Multiple severity levels: trace, debug, info, warn, error, critical
//   - Colored console output for easy debugging
//   - Thread-safe by default
//
// LEARNING NOTE: In production systems, structured logging (JSON format) is preferred
// because log aggregation tools (ELK Stack, Datadog) can parse and index fields.
// For this project, we use human-readable format for easier development.
// ====================================================================================

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <memory>
#include <string>

namespace dopp::common {

/// Initialize the global logger for a service.
/// Call this ONCE at the start of main() before any logging.
///
/// @param service_name  Name shown in log output (e.g., "saga-engine", "payment-service")
/// @param log_level     Minimum level to display (default: "info")
///                      Options: "trace", "debug", "info", "warn", "error", "critical"
inline void init_logger(const std::string& service_name,
                        const std::string& log_level = "info") {
    // Create a console logger with color support
    // The "mt" suffix means "multi-threaded" — thread-safe logging
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();

    // Log pattern breakdown:
    //   %Y-%m-%d %H:%M:%S.%e  → Timestamp with milliseconds
    //   %n                     → Logger name (service_name)
    //   %^%l%$                 → Log level with color (info=green, warn=yellow, error=red)
    //   %t                     → Thread ID (crucial for debugging concurrency issues)
    //   %v                     → The actual log message
    console_sink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] [thread:%t] %v");

    auto logger = std::make_shared<spdlog::logger>(service_name, console_sink);

    // Set the minimum log level
    if (log_level == "trace")    logger->set_level(spdlog::level::trace);
    else if (log_level == "debug") logger->set_level(spdlog::level::debug);
    else if (log_level == "info")  logger->set_level(spdlog::level::info);
    else if (log_level == "warn")  logger->set_level(spdlog::level::warn);
    else if (log_level == "error") logger->set_level(spdlog::level::err);
    else logger->set_level(spdlog::level::info);

    // Register as the default logger so spdlog::info() works globally
    spdlog::set_default_logger(logger);

    // Flush logs immediately on warning or above (don't lose error logs on crash)
    spdlog::flush_on(spdlog::level::warn);

    spdlog::info("Logger initialized for service: {}", service_name);
}

/// Get the current default logger instance.
/// Useful when you need to pass the logger to a class constructor.
inline std::shared_ptr<spdlog::logger> get_logger() {
    return spdlog::default_logger();
}

} // namespace dopp::common
