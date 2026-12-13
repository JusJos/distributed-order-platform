// Copyright (c) 2026 Distributed Order Processing Platform
#include <common/pg_client.hpp>
#include <spdlog/spdlog.h>

#include <memory>
#include <unordered_map>

namespace dopp::common {

PgClient::PgClient(const std::string& connection_string)
    : connection_string_(connection_string) {
    spdlog::info("Connecting to PostgreSQL...");
    // Fail fast at startup if the DB is unreachable (opens this thread's connection).
    spdlog::info("PostgreSQL connected successfully (server version: {})", conn().server_version());
}

PgClient::~PgClient() = default;

pqxx::connection& PgClient::conn() {
    // One connection per (thread, client). Reopened transparently if it dropped.
    thread_local std::unordered_map<const PgClient*, std::unique_ptr<pqxx::connection>> per_thread;
    auto& c = per_thread[this];
    if (!c || !c->is_open()) {
        if (c) spdlog::warn("PostgreSQL connection lost on this thread; reconnecting");
        c = std::make_unique<pqxx::connection>(connection_string_);
    }
    return *c;
}

std::unique_ptr<pqxx::work> PgClient::begin_transaction() {
    return std::make_unique<pqxx::work>(conn());
}

bool PgClient::is_connected() const {
    try { return const_cast<PgClient*>(this)->conn().is_open(); } catch (...) { return false; }
}

void PgClient::reconnect() { (void)conn(); }  // conn() already reopens a dropped connection

} // namespace dopp::common
