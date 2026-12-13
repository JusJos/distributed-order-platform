// ====================================================================================
// Event Store — Implementation
// ====================================================================================

#include <saga/event_store.hpp>
#include <common/uuid.hpp>
#include <spdlog/spdlog.h>

namespace dopp::saga {

EventStore::EventStore(dopp::common::PgClient& db) : db_(db) {}

void EventStore::append(const SagaEvent& event) {
    std::string eid = event.event_id.empty() ? dopp::common::generate_uuid() : event.event_id;
    std::string payload_str = event.payload.is_null() ? "{}" : event.payload.dump();

    try {
        db_.execute(
            "INSERT INTO saga.saga_events (event_id, saga_id, step_name, event_type, payload) "
            "VALUES ($1, $2, $3, $4, $5::jsonb)",
            eid, event.saga_id, event.step_name, event.event_type, payload_str
        );
        spdlog::debug("Appended event {} ({}) for saga {}", eid, event.event_type, event.saga_id);
    } catch (const std::exception& e) {
        spdlog::error("Failed to append saga event for saga {}: {}", event.saga_id, e.what());
        throw;
    }
}

std::vector<SagaEvent> EventStore::get_events_for_saga(const std::string& saga_id) {
    std::vector<SagaEvent> events;
    try {
        auto res = db_.execute(
            "SELECT event_id, saga_id, step_name, event_type, payload, created_at "
            "FROM saga.saga_events WHERE saga_id = $1 ORDER BY created_at ASC",
            saga_id
        );

        for (const auto& row : res) {
            SagaEvent evt;
            evt.event_id = row["event_id"].as<std::string>();
            evt.saga_id = row["saga_id"].as<std::string>();
            evt.step_name = row["step_name"].as<std::string>();
            evt.event_type = row["event_type"].as<std::string>();
            std::string p_str = row["payload"].c_str();
            evt.payload = nlohmann::json::parse(p_str.empty() ? "{}" : p_str);
            evt.created_at = row["created_at"].as<std::string>();
            events.push_back(evt);
        }
    } catch (const std::exception& e) {
        spdlog::error("Failed to fetch events for saga {}: {}", saga_id, e.what());
    }
    return events;
}

std::vector<SagaEvent> EventStore::get_recent_events(int limit) {
    std::vector<SagaEvent> events;
    try {
        auto res = db_.execute(
            "SELECT event_id, saga_id, step_name, event_type, payload, created_at "
            "FROM saga.saga_events ORDER BY created_at DESC LIMIT $1",
            limit
        );

        for (const auto& row : res) {
            SagaEvent evt;
            evt.event_id = row["event_id"].as<std::string>();
            evt.saga_id = row["saga_id"].as<std::string>();
            evt.step_name = row["step_name"].as<std::string>();
            evt.event_type = row["event_type"].as<std::string>();
            std::string p_str = row["payload"].c_str();
            evt.payload = nlohmann::json::parse(p_str.empty() ? "{}" : p_str);
            evt.created_at = row["created_at"].as<std::string>();
            events.push_back(evt);
        }
    } catch (const std::exception& e) {
        spdlog::error("Failed to fetch recent events: {}", e.what());
    }
    return events;
}

} // namespace dopp::saga

namespace dopp::saga {

void EventStore::append_batch(pqxx::work& tx, const std::vector<SagaEvent>& events) {
    if (events.empty()) return;
    nlohmann::json rows = nlohmann::json::array();
    for (const auto& e : events) {
        rows.push_back({{"saga_id", e.saga_id}, {"step_name", e.step_name}, {"event_type", e.event_type},
                        {"payload", e.payload.is_null() ? nlohmann::json::object() : e.payload},
                        {"created_at", e.created_at.empty() ? nullptr : nlohmann::json(e.created_at)}});
    }
    tx.exec_params(
        "INSERT INTO saga.saga_events (saga_id, step_name, event_type, payload, created_at) "
        "SELECT saga_id, step_name, event_type, payload, COALESCE(created_at, clock_timestamp()) "
        "FROM jsonb_to_recordset($1::jsonb) AS e(saga_id uuid, step_name text, event_type text, payload jsonb, created_at timestamptz)",
        rows.dump());
}

} // namespace dopp::saga
