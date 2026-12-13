#pragma once
// ====================================================================================
// Circuit Breaker — Prevents cascading failures in distributed systems
// ====================================================================================
// The Circuit Breaker pattern was popularized by Michael Nygard in "Release It!" and
// later implemented in Netflix's Hystrix library. It prevents a service from
// repeatedly calling a failing downstream service, giving it time to recover.
//
// HOW IT WORKS (like an electrical circuit breaker):
//
//   CLOSED (normal) ──[failures >= threshold]──► OPEN (blocking)
//       ▲                                            │
//       │                                     [timeout expires]
//       │                                            ▼
//       └──────[successes >= threshold]───── HALF_OPEN (testing)
//                                                    │
//                                             [any failure]
//                                                    ▼
//                                              OPEN (blocking)
//
// States:
//   CLOSED   → All requests pass through. Failures are counted.
//   OPEN     → All requests are REJECTED immediately (fail-fast). No network call.
//   HALF_OPEN → A limited number of test requests pass through.
//               If they succeed → CLOSED. If they fail → back to OPEN.
//
// WHY THIS MATTERS:
//   Without a circuit breaker, if the payment service goes down, every order
//   request will hang for 10 seconds (timeout), consuming threads and memory.
//   With hundreds of concurrent orders, this cascades: saga engine runs out of
//   threads → saga engine goes down → frontend goes down. Circuit breaker
//   detects the failure early and returns errors instantly.
//
// INTERVIEW TIP: Circuit breakers are a key part of the "Resilience" pillar
// in microservices architecture. Other patterns include: retry, timeout,
// bulkhead, and rate limiting. Know how they work together.
// ====================================================================================

#include <string>
#include <mutex>
#include <chrono>
#include <stdexcept>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace dopp::common {

/// Circuit breaker states.
enum class CircuitState { CLOSED, OPEN, HALF_OPEN };

/// Convert CircuitState to human-readable string.
inline std::string to_string(CircuitState state) {
    switch (state) {
        case CircuitState::CLOSED:    return "CLOSED";
        case CircuitState::OPEN:      return "OPEN";
        case CircuitState::HALF_OPEN: return "HALF_OPEN";
        default: return "UNKNOWN";
    }
}

/// Configuration for a circuit breaker instance.
struct CircuitBreakerConfig {
    int failure_threshold = 5;                    ///< Failures before opening
    int success_threshold_in_half_open = 3;       ///< Successes in half-open to close
    std::chrono::seconds open_duration{30};        ///< How long to stay open before testing
};

/// Thread-safe circuit breaker implementation.
///
/// Usage:
///   CircuitBreaker cb("payment-service");
///   try {
///       auto result = cb.execute([&]() {
///           return http_client.post("/payment/charge", body);
///       });
///   } catch (const std::runtime_error& e) {
///       // Circuit is open — request was NOT sent
///   }
class CircuitBreaker {
public:
    explicit CircuitBreaker(const std::string& name, CircuitBreakerConfig config = {});

    /// Execute a callable through the circuit breaker.
    ///
    /// TEMPLATE METHOD: This must be in the header because C++ compiles templates
    /// at the call site. The compiler needs to see the full implementation to
    /// generate code for each specific callable type (lambda, function pointer, etc.)
    ///
    /// @param func  Any callable (lambda, function, functor)
    /// @return      Whatever func() returns
    /// @throws      std::runtime_error if circuit is OPEN
    /// @throws      Whatever func() throws (also records as failure)
    template<typename F>
    auto execute(F&& func) -> decltype(func()) {
        // Check if we're allowed to make the call
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!is_call_permitted()) {
                spdlog::warn("Circuit breaker '{}' is OPEN — rejecting call", name_);
                throw std::runtime_error("Circuit breaker '" + name_ + "' is OPEN");
            }
        }

        // Try the call
        try {
            auto result = func();
            record_success();
            return result;
        } catch (...) {
            record_failure();
            throw; // Re-throw the original exception
        }
    }

    CircuitState get_state() const;
    std::string get_name() const;
    int get_failure_count() const;
    int get_success_count() const;
    void reset();

    /// Serialize state to JSON for the monitoring dashboard.
    nlohmann::json to_json() const;

private:
    std::string name_;
    CircuitBreakerConfig config_;
    CircuitState state_ = CircuitState::CLOSED;
    int failure_count_ = 0;
    int success_count_ = 0;
    std::chrono::steady_clock::time_point last_failure_time_;
    mutable std::mutex mutex_;

    void record_success();
    void record_failure();
    bool is_call_permitted();
    void try_transition_to_half_open();
};

} // namespace dopp::common
