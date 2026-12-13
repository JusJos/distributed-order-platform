// ====================================================================================
// Redis Client — Implementation
// ====================================================================================

#include <common/redis_client.hpp>

namespace dopp::common {

RedisClient::RedisClient(const std::string& uri) {
    spdlog::info("Connecting to Redis at {}...", uri);
    try {
        redis_ = std::make_unique<sw::redis::Redis>(uri);

        // Verify connection with a PING command
        if (ping()) {
            spdlog::info("Redis connected successfully");
        }
    } catch (const sw::redis::Error& e) {
        spdlog::error("Failed to connect to Redis: {}", e.what());
        throw;
    }
}

// ---- Basic Key-Value Operations ----

void RedisClient::set(const std::string& key, const std::string& value,
                      std::chrono::seconds ttl) {
    try {
        if (ttl.count() > 0) {
            redis_->setex(key, ttl, value);
        } else {
            redis_->set(key, value);
        }
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis SET failed for key '{}': {}", key, e.what());
        throw;
    }
}

std::optional<std::string> RedisClient::get(const std::string& key) {
    try {
        auto val = redis_->get(key);
        if (val) {
            return *val;
        }
        return std::nullopt;
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis GET failed for key '{}': {}", key, e.what());
        throw;
    }
}

bool RedisClient::del(const std::string& key) {
    try {
        return redis_->del(key) > 0;
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis DEL failed for key '{}': {}", key, e.what());
        throw;
    }
}

bool RedisClient::exists(const std::string& key) {
    try {
        return redis_->exists(key) > 0;
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis EXISTS failed for key '{}': {}", key, e.what());
        throw;
    }
}

long long RedisClient::incr(const std::string& key) {
    try {
        return redis_->incr(key);
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis INCR failed for key '{}': {}", key, e.what());
        throw;
    }
}

// ---- Hash Operations ----

void RedisClient::set_hash(const std::string& key, const std::string& field,
                           const std::string& value) {
    try {
        redis_->hset(key, field, value);
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis HSET failed for key '{}' field '{}': {}", key, field, e.what());
        throw;
    }
}

std::optional<std::string> RedisClient::get_hash(const std::string& key,
                                                  const std::string& field) {
    try {
        auto val = redis_->hget(key, field);
        if (val) return *val;
        return std::nullopt;
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis HGET failed for key '{}' field '{}': {}", key, field, e.what());
        throw;
    }
}

std::unordered_map<std::string, std::string> RedisClient::get_all_hash(const std::string& key) {
    std::unordered_map<std::string, std::string> result;
    try {
        redis_->hgetall(key, std::inserter(result, result.begin()));
        return result;
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis HGETALL failed for key '{}': {}", key, e.what());
        throw;
    }
}

// ---- Distributed Locking ----

bool RedisClient::acquire_lock(const std::string& lock_key, std::chrono::seconds ttl) {
    try {
        // SETNX (SET if Not eXists) with TTL — the atomic lock acquisition
        //
        // WHY atomic? Because SET with NX and EX is a SINGLE Redis command.
        // Between checking "does the key exist?" and "set the key", no other
        // client can interfere. This is what makes it safe for distributed locking.
        //
        // The TTL prevents deadlocks: if the lock holder crashes without releasing
        // the lock, it will auto-expire after 'ttl' seconds.
        auto result = redis_->set(lock_key, "locked",
                                   std::chrono::milliseconds(ttl),
                                   sw::redis::UpdateType::NOT_EXIST);
        if (result) {
            spdlog::debug("Lock acquired: {}", lock_key);
            return true;
        }
        spdlog::debug("Lock already held: {}", lock_key);
        return false;
    } catch (const sw::redis::Error& e) {
        spdlog::error("Failed to acquire lock '{}': {}", lock_key, e.what());
        return false;
    }
}

bool RedisClient::release_lock(const std::string& lock_key) {
    try {
        bool released = del(lock_key);
        if (released) {
            spdlog::debug("Lock released: {}", lock_key);
        }
        return released;
    } catch (const sw::redis::Error& e) {
        spdlog::error("Failed to release lock '{}': {}", lock_key, e.what());
        return false;
    }
}

// ---- Pub/Sub ----

void RedisClient::publish(const std::string& channel, const std::string& message) {
    try {
        redis_->publish(channel, message);
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis PUBLISH failed on channel '{}': {}", channel, e.what());
        throw;
    }
}

// ---- TTL Management ----

void RedisClient::set_expiry(const std::string& key, std::chrono::seconds ttl) {
    try {
        redis_->expire(key, ttl);
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis EXPIRE failed for key '{}': {}", key, e.what());
        throw;
    }
}

long long RedisClient::ttl(const std::string& key) {
    try {
        return redis_->ttl(key);
    } catch (const sw::redis::Error& e) {
        spdlog::error("Redis TTL failed for key '{}': {}", key, e.what());
        throw;
    }
}

bool RedisClient::ping() {
    try {
        auto reply = redis_->ping();
        return reply == "PONG";
    } catch (const sw::redis::Error& e) {
        spdlog::warn("Redis PING failed: {}", e.what());
        return false;
    }
}

} // namespace dopp::common
