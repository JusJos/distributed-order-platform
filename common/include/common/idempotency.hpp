#pragma once
// ====================================================================================
// Idempotency Checker — Prevents duplicate request processing
// ====================================================================================
// In distributed systems, the same request can arrive multiple times due to:
//   - Network retries (client didn't get response, so it retries)
//   - Load balancer retries
//   - User double-clicking "Place Order"
//
// Without idempotency, a payment could be charged twice for the same order!
//
// HOW IT WORKS:
//   1. Client sends request with header: Idempotency-Key: "order-abc-123"
//   2. Server checks Redis: does this key exist?
//      - YES → Return the cached response (no processing)
//      - NO  → Lock the key in Redis, process the request, cache the response
//
// WHY REDIS?
//   Redis SETNX is atomic — even if two identical requests arrive at the exact
//   same millisecond on different service instances, only ONE will acquire the lock.
// ====================================================================================

#include <string>
#include <optional>
#include <chrono>
#include <common/redis_client.hpp>
#include <spdlog/spdlog.h>

namespace dopp::common {

/// Checks and enforces idempotency using Redis-backed keys.
class IdempotencyChecker {
public:
    explicit IdempotencyChecker(RedisClient& redis) : redis_(redis) {}

    /// Check if a request with this key has already been processed.
    ///
    /// @param key          Unique idempotency key (e.g., "order:create:abc123")
    /// @param ttl_seconds  How long to keep the key (default: 1 hour)
    /// @return             Cached response JSON if already processed, nullopt if new request
    std::optional<std::string> check_and_lock(const std::string& key,
                                               int ttl_seconds = 3600) {
        std::string redis_key = "idempotency:" + key;

        // Step 1: Check if already processed
        auto cached = redis_.get(redis_key);
        if (cached.has_value()) {
            spdlog::info("Idempotency hit for key '{}' — returning cached response", key);
            return cached;
        }

        // Step 2: Try to acquire lock (SETNX)
        bool locked = redis_.acquire_lock(redis_key + ":lock",
                                           std::chrono::seconds(ttl_seconds));
        if (!locked) {
            // Another instance is currently processing this request
            spdlog::warn("Idempotency key '{}' is being processed by another instance", key);
            return "PROCESSING";
        }

        // Lock acquired — this is a new request
        spdlog::debug("Idempotency key '{}' is new — proceeding with processing", key);
        return std::nullopt;
    }

    /// Store the response for a completed request.
    void store_response(const std::string& key, const std::string& response_json,
                        int ttl_seconds = 3600) {
        std::string redis_key = "idempotency:" + key;
        redis_.set(redis_key, response_json, std::chrono::seconds(ttl_seconds));
        redis_.release_lock(redis_key + ":lock");
        spdlog::debug("Idempotency response cached for key '{}'", key);
    }

    /// Clear an idempotency key (for testing or manual cleanup).
    void clear(const std::string& key) {
        std::string redis_key = "idempotency:" + key;
        redis_.del(redis_key);
        redis_.release_lock(redis_key + ":lock");
    }

private:
    RedisClient& redis_;
};

} // namespace dopp::common
