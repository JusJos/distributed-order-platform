#pragma once
// ====================================================================================
// UUID Generator — Creates universally unique identifiers for all entities
// ====================================================================================
// UUIDs (Universally Unique Identifiers) are 128-bit values used as primary keys
// across distributed systems. We use UUID v4 (random) which generates IDs like:
//   "550e8400-e29b-41d4-a716-446655440000"
//
// WHY UUIDs instead of auto-increment IDs?
//   1. No central authority needed — any service can generate IDs independently
//   2. No coordination — unlike sequences, no database round-trip to get next ID
//   3. Merge-safe — IDs from different databases will never collide
//   4. Security — IDs are not guessable (unlike /orders/1, /orders/2, /orders/3)
//
// INTERVIEW TIP: UUID v4 has a collision probability of ~1 in 2^122. You'd need to
// generate 1 billion UUIDs per second for 85 years to have a 50% chance of collision.
// ====================================================================================

#include <string>
#include <random>

// stduuid provides a standards-track UUID implementation
#define UUID_SYSTEM_GENERATOR
#include <uuid.h>

namespace dopp::common {

/// Generate a new UUID v4 (random) string.
/// Thread-safe — each call creates a unique ID.
///
/// @return UUID string like "550e8400-e29b-41d4-a716-446655440000"
inline std::string generate_uuid() {
    // Use the system's random number generator for UUID v4
    static thread_local std::mt19937 gen{std::random_device{}()};
    static thread_local uuids::uuid_random_generator uuid_gen{gen};

    // Generate and convert to string
    return uuids::to_string(uuid_gen());
}

} // namespace dopp::common
