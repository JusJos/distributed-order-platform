#pragma once
// ====================================================================================
// Retry with Exponential Backoff + Jitter
// ====================================================================================
// When a service call fails, blindly retrying immediately is dangerous:
//   1. The service might be temporarily overloaded
//   2. All clients retrying at once creates a "thundering herd"
//   3. Immediate retries waste resources on a service that needs time to recover
//
// EXPONENTIAL BACKOFF solves this by waiting longer between each retry:
//   Attempt 1: wait 100ms
//   Attempt 2: wait 200ms  (100 * 2^1)
//   Attempt 3: wait 400ms  (100 * 2^2)
//   Attempt 4: wait 800ms  (100 * 2^3)
//
// JITTER adds randomness to the delay to prevent synchronized retries.
// Without jitter, if 100 clients all fail at the same time, they all retry
// at 100ms, then all retry at 200ms, etc. — still a thundering herd!
// With jitter, they spread out randomly within each window.
//
// INTERVIEW TIP: AWS recommends "Full Jitter" (random between 0 and computed delay)
// for best performance. We use "Decorrelated Jitter" which adds randomness of 0-25%
// of the computed delay. Both are valid approaches.
// See: https://aws.amazon.com/blogs/architecture/exponential-backoff-and-jitter/
// ====================================================================================

#include <chrono>
#include <thread>
#include <random>
#include <string>
#include <stdexcept>
#include <cmath>
#include <spdlog/spdlog.h>

namespace dopp::common {

/// Configuration for retry behavior.
struct RetryConfig {
    int max_retries = 3;                                          ///< Maximum number of retry attempts
    std::chrono::milliseconds base_delay{100};                     ///< Initial delay before first retry
    std::chrono::milliseconds max_delay{5000};                     ///< Cap on delay (won't exceed this)
    double multiplier = 2.0;                                       ///< Delay multiplier per attempt
};

/// Execute a callable with retry and exponential backoff + jitter.
///
/// @tparam F     Callable type (lambda, function pointer, functor)
/// @param func   The operation to retry
/// @param config Retry configuration
/// @param name   Human-readable name for logging
/// @return       Whatever func() returns on success
/// @throws       The last exception if all retries are exhausted
///
/// Usage:
///   auto result = retry_with_backoff([&]() {
///       return http_client.post("/payment/charge", body);
///   }, {.max_retries = 3}, "payment-charge");
template<typename F>
auto retry_with_backoff(F&& func, RetryConfig config = {},
                        const std::string& name = "operation") -> decltype(func()) {
    // Thread-local random engine for jitter (thread-safe, no mutex needed)
    static thread_local std::mt19937 rng{std::random_device{}()};

    std::exception_ptr last_exception;

    for (int attempt = 0; attempt <= config.max_retries; ++attempt) {
        try {
            return func();
        } catch (const std::exception& e) {
            last_exception = std::current_exception();

            if (attempt == config.max_retries) {
                spdlog::error("'{}' failed after {} attempts. Last error: {}",
                             name, attempt + 1, e.what());
                break;
            }

            // Calculate delay with exponential backoff
            // delay = base_delay * multiplier^attempt
            auto delay_ms = static_cast<long long>(
                config.base_delay.count() * std::pow(config.multiplier, attempt)
            );

            // Cap at max_delay
            delay_ms = std::min<long long>(delay_ms, config.max_delay.count());   // rep is long on Linux, long long on Windows

            // Add jitter: random value between 0 and delay/4
            std::uniform_int_distribution<long long> jitter_dist(0, delay_ms / 4);
            delay_ms += jitter_dist(rng);

            spdlog::warn("'{}' attempt {}/{} failed: {}. Retrying in {}ms...",
                        name, attempt + 1, config.max_retries + 1,
                        e.what(), delay_ms);

            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }

    // All retries exhausted — re-throw the last exception
    std::rethrow_exception(last_exception);
}

} // namespace dopp::common
