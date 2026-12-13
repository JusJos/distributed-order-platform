#pragma once
// ====================================================================================
// PostgreSQL Client — RAII-based database connection wrapper
// ====================================================================================
// Uses libpqxx (https://github.com/jtv/libpqxx), the official C++ PostgreSQL client.
//
// KEY C++ CONCEPTS DEMONSTRATED:
//   - RAII (Resource Acquisition Is Initialization):
//     The database connection is acquired in the constructor and released in the
//     destructor. This guarantees the connection is ALWAYS cleaned up, even if
//     an exception is thrown. No manual cleanup needed.
//
//   - Move Semantics:
//     Database connections are non-copyable (you can't have two objects managing
//     the same connection) but movable (ownership can be transferred).
//
//   - Smart Pointers:
//     We use std::unique_ptr to manage the connection lifecycle. When the PgClient
//     object is destroyed, the unique_ptr automatically deletes the connection.
//
// INTERVIEW TIP: RAII is the #1 most important C++ idiom. In interviews, whenever
// you discuss resource management (files, sockets, locks, DB connections), mention
// RAII. It's what separates C++ from C and makes manual memory management safe.
// ====================================================================================

#include <string>
#include <memory>
#include <functional>
#include <pqxx/pqxx>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace dopp::common {

using json = nlohmann::json;

/// RAII wrapper around a PostgreSQL connection.
///
/// Usage:
///   PgClient db("host=localhost dbname=order_platform user=dopp password=dopp_dev");
///   auto result = db.execute("SELECT * FROM saga.saga_instances WHERE status = $1", "RUNNING");
///   for (const auto& row : result) {
///       std::string id = row["saga_id"].as<std::string>();
///   }
class PgClient {
public:
    /// Construct a new PostgreSQL client and establish a connection.
    /// @param connection_string  libpq-style connection string
    /// @throws pqxx::broken_connection if connection fails
    explicit PgClient(const std::string& connection_string);

    /// Destructor — connection is automatically closed via RAII.
    /// The unique_ptr releases the pqxx::connection, which closes the socket.
    ~PgClient();

    // ---------------------------------------------------------------------------------
    // Move semantics: Allow transferring ownership of the connection
    // ---------------------------------------------------------------------------------
    // WHY: A database connection is a unique resource (like a file handle).
    // You can't copy it (two objects managing one connection = disaster),
    // but you CAN move it (transfer ownership from one object to another).
    PgClient(PgClient&& other) noexcept = default;
    PgClient& operator=(PgClient&& other) noexcept = default;

    // Delete copy operations — copying a DB connection makes no sense
    PgClient(const PgClient&) = delete;
    PgClient& operator=(const PgClient&) = delete;

    // ---------------------------------------------------------------------------------
    // Query execution methods
    // ---------------------------------------------------------------------------------

    /// Execute a SQL query and return the result set.
    /// Uses parameterized queries to prevent SQL injection.
    ///
    /// @param sql     SQL query with $1, $2, ... placeholders
    /// @param args    Parameter values (automatically escaped by libpqxx)
    /// @return        Result set (iterable rows)
    ///
    /// Example:
    ///   auto result = db.execute("SELECT * FROM users WHERE name = $1 AND age > $2", "Alice", 25);
    template<typename... Args>
    pqxx::result execute(const std::string& sql, Args&&... args) {
        try {
            // pqxx::work creates a transaction — all queries run within it
            // If work goes out of scope without commit(), it automatically rolls back
            pqxx::work txn(conn());
            pqxx::result result = txn.exec_params(sql, std::forward<Args>(args)...);
            txn.commit();
            return result;
        } catch (const pqxx::sql_error& e) {
            spdlog::error("SQL error: {} | Query: {}", e.what(), e.query());
            throw;
        }
    }

    /// Execute a query that should return exactly one row.
    /// Throws if zero or multiple rows are returned.
    template<typename... Args>
    pqxx::row execute_one(const std::string& sql, Args&&... args) {
        auto result = execute(sql, std::forward<Args>(args)...);
        if (result.empty()) {
            throw std::runtime_error("Expected one row, got zero");
        }
        if (result.size() > 1) {
            throw std::runtime_error("Expected one row, got " + std::to_string(result.size()));
        }
        return result[0];
    }

    /// Execute a query within an existing transaction.
    /// Use this when you need multiple queries in the same transaction
    /// (e.g., inserting a journal entry AND its ledger lines atomically).
    template<typename... Args>
    pqxx::result execute_in_txn(pqxx::work& txn, const std::string& sql, Args&&... args) {
        try {
            return txn.exec_params(sql, std::forward<Args>(args)...);
        } catch (const pqxx::sql_error& e) {
            spdlog::error("SQL error in transaction: {} | Query: {}", e.what(), e.query());
            throw;
        }
    }

    /// Begin a new transaction. The caller is responsible for committing or
    /// rolling back. Uses RAII — if the returned work object is destroyed
    /// without commit(), the transaction is automatically rolled back.
    ///
    /// DESIGN PATTERN: This is the Transaction Script pattern — the caller
    /// controls the transaction boundary, allowing multiple operations to
    /// be grouped atomically.
    ///
    /// Example:
    ///   auto txn = db.begin_transaction();
    ///   db.execute_in_txn(*txn, "INSERT INTO ...", ...);
    ///   db.execute_in_txn(*txn, "INSERT INTO ...", ...);
    ///   txn->commit(); // Both inserts succeed or neither does
    std::unique_ptr<pqxx::work> begin_transaction();

    /// Check if the database connection is still alive.
    bool is_connected() const;

    /// Attempt to reconnect if the connection was lost.
    void reconnect();

    /// Get raw connection (for advanced use cases).
    /// Connection-per-thread: each calling thread lazily gets (and reuses) its own pqxx::connection.
    /// pqxx connections are not thread-safe, and the HTTP servers + saga workers are multi-threaded.
    pqxx::connection& connection() { return conn(); }
    pqxx::connection& conn();

private:
    std::string connection_string_;
};

} // namespace dopp::common
