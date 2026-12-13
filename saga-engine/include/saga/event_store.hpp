#pragma once
// ====================================================================================
// Event Store — Append-only log for Saga events
// ====================================================================================
// Uses Event Sourcing principles: every state change generates an event.
// The event log is append-only, providing auditability and replayability.
// ====================================================================================

#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <common/pg_client.hpp>

namespace dopp::saga {

struct SagaEvent {
    std::string event_id;
    std::string saga_id;
    std::string step_name;
    std::string event_type; // SAGA_STARTED, STEP_STARTED, STEP_COMPLETED, STEP_FAILED, COMPENSATION_STARTED, COMPENSATION_COMPLETED, SAGA_COMPLETED, SAGA_COMPENSATED, SAGA_FAILED
    nlohmann::json payload;
    std::string created_at;

    nlohmann::json to_json() const {
        return {
            {"event_id", event_id},
            {"saga_id", saga_id},
            {"step_name", step_name},
            {"event_type", event_type},
            {"payload", payload},
            {"created_at", created_at}
        };
    }
};

class EventStore {
public:
    explicit EventStore(dopp::common::PgClient& db);

    void append(const SagaEvent& event);
    /// Append many events inside the caller's transaction, in one round trip.
    void append_batch(pqxx::work& tx, const std::vector<SagaEvent>& events);
    std::vector<SagaEvent> get_events_for_saga(const std::string& saga_id);
    std::vector<SagaEvent> get_recent_events(int limit = 50);

private:
    dopp::common::PgClient& db_;
};

} // namespace dopp::saga
