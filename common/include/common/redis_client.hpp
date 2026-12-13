#pragma once
// ====================================================================================
// Redis Client — Cache, distributed locks, and pub/sub wrapper
// ====================================================================================
// Uses redis-plus-plus (https://github.com/sewenew/redis-plus-plus), a modern C++
// wrapper over the hiredis C library.
//
// Redis is used in this project for:
//   1. CACHING: Saga state cached for fast reads (avoid hitting PostgreSQL)
//   2. DISTRIBUTED LOCKS: Ensure only one instance processes a saga at a time
//   3. CIRCUIT BREAKER STATE: Shared across all instances of a service
//   4. IDEMPOTENCY KEYS: Deduplicate API requests with TTL-based expiry
//   5. PUB/SUB: Real-time dashboard updates
//
// KEY CONCEPT — Distributed Locking with Redis:
//   In a distributed system, multiple instances of the saga engine might run.
//   To prevent two instances from processing the same saga simultaneously,
//   we use Redis SETNX (SET if Not eXists) with a TTL:
//
//     SETNX saga:lock:abc123 "instance-1" EX 30
//
//   This atomically sets the key ONLY if it doesn't exist, with a 30-second expiry.
//   If another instance tries to acquire the same lock, SETNX returns false.
//   The TTL prevents deadlocks — if the holder crashes, the lock auto-expires.
//
// INTERVIEW TIP: Redis-based locking has a known issue called the "split-brain"
// problem. For production, look into Redlock (redis.io/docs/manual/patterns/distributed-locks).
// For this project, simple SETNX is sufficient.
// ====================================================================================

#include <string>
#include <optional>
#include <unordered_map>
#include <chrono>
#include <memory>
#include <sw/redis++/redis++.h>
#include <spdlog/spdlog.h>

namespace dopp::common {

/// RAII wrapper around Redis connection with high-level operations.
class RedisClient {
public:
    /// Connect to a Redis server.
    /// @param uri  Redis URI in format "tcp://host:port" (default: "tcp://127.0.0.1:6379")
    explicit RedisClient(const std::string& uri = "tcp://127.0.0.1:6379");

    ~RedisClient() = default;

    // Move-only (Redis connection is a unique resource)
    RedisClient(RedisClient&&) = default;
    RedisClient& operator=(RedisClient&&) = default;
    RedisClient(const RedisClient&) = delete;
    RedisClient& operator=(const RedisClient&) = delete;

    // ---------------------------------------------------------------------------------
    // Basic Key-Value Operations
    // ---------------------------------------------------------------------------------

    /// Set a key-value pair, optionally with a TTL (Time-To-Live).
    /// @param key    Redis key
    /// @param value  String value to store
    /// @param ttl    Optional expiry duration (e.g., std::chrono::seconds(60))
    void set(const std::string& key, const std::string& value,
             std::chrono::seconds ttl = std::chrono::seconds(0));

    /// Get the value for a key.
    /// @return std::nullopt if key doesn't exist, otherwise the value
    ///
    /// LEARNING NOTE: std::optional is C++17's way of representing "might not have a value."
    /// It's safer than returning empty strings or using sentinel values.
    std::optional<std::string> get(const std::string& key);

    /// Delete a key.
    /// @return true if the key existed and was deleted
    bool del(const std::string& key);

    /// Check if a key exists.
    bool exists(const std::string& key);

    /// Increment an integer value atomically.
    /// Creates the key with value 1 if it doesn't exist.
    /// ATOMIC = thread-safe, no race conditions even with concurrent access.
    long long incr(const std::string& key);

    // ---------------------------------------------------------------------------------
    // Hash Operations (for structured data like saga state)
    // ---------------------------------------------------------------------------------
    // Redis hashes are like nested dictionaries:
    //   HSET saga:state:abc123 "status" "RUNNING"
    //   HSET saga:state:abc123 "current_step" "PROCESS_PAYMENT"
    //   HGET saga:state:abc123 "status" → "RUNNING"

    void set_hash(const std::string& key, const std::string& field,
                  const std::string& value);

    std::optional<std::string> get_hash(const std::string& key,
                                         const std::string& field);

    std::unordered_map<std::string, std::string> get_all_hash(const std::string& key);

    // ---------------------------------------------------------------------------------
    // Distributed Locking
    // ---------------------------------------------------------------------------------

    /// Attempt to acquire a distributed lock.
    /// Uses Redis SETNX (SET if Not eXists) with TTL to prevent deadlocks.
    ///
    /// @param lock_key  Lock identifier (e.g., "saga:lock:abc123")
    /// @param ttl       Lock expiry — prevents deadlock if holder crashes
    /// @return true if lock was acquired, false if already held by someone else
    bool acquire_lock(const std::string& lock_key,
                      std::chrono::seconds ttl = std::chrono::seconds(30));

    /// Release a distributed lock.
    /// @return true if the lock was released
    bool release_lock(const std::string& lock_key);

    // ---------------------------------------------------------------------------------
    // Pub/Sub (for real-time dashboard updates)
    // ---------------------------------------------------------------------------------

    /// Publish a message to a Redis channel.
    /// Dashboard subscribes to these channels for real-time updates.
    void publish(const std::string& channel, const std::string& message);

    // ---------------------------------------------------------------------------------
    // TTL Management
    // ---------------------------------------------------------------------------------

    /// Set an expiry on an existing key.
    void set_expiry(const std::string& key, std::chrono::seconds ttl);

    /// Check remaining TTL of a key.
    /// @return seconds until expiry, or -1 if no expiry, -2 if key doesn't exist
    long long ttl(const std::string& key);

    /// Check connection health.
    bool ping();

private:
    std::unique_ptr<sw::redis::Redis> redis_;
};

} // namespace dopp::common
