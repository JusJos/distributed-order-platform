// ====================================================================================
// Saga Orchestrator: Implementation (see header for the execution model)
// ====================================================================================

#include <saga/saga_orchestrator.hpp>
#include <saga/saga_state_machine.hpp>
#include <common/uuid.hpp>
#include <common/retry.hpp>
#include <spdlog/spdlog.h>
#include <pqxx/pqxx>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace dopp::saga {

namespace {

constexpr int kHeartbeatMs = 2000;   // engine heartbeat + lease renewal period
constexpr int kStaleSeconds = 6;     // 3 missed heartbeats: the engine is presumed dead

int env_int(const char* name, int fallback) {
    const char* v = std::getenv(name);
    if (!v || !*v) return fallback;
    try { return std::stoi(v); } catch (...) { return fallback; }
}

// Fingerprint of the request body, to detect an Idempotency-Key reused for a different order.
// nlohmann::json objects dump with sorted keys, so equal bodies hash equal.
std::string fnv1a_hex(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", h);
    return buf;
}

// Events of the saga this worker thread is running, flushed with the next checkpoint.
thread_local std::vector<SagaEvent> t_pending_events;

std::string utc_now_micros() {
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::time_t secs = static_cast<std::time_t>(us / 1000000);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &secs);
#else
    gmtime_r(&secs, &tm);
#endif
    char date[32], out[48];
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &tm);
    std::snprintf(out, sizeof(out), "%s.%06lld+00", date, static_cast<long long>(us % 1000000));
    return out;
}

// One keep-alive connection per (worker thread, participant service).
dopp::common::HttpClient& http_client_for(const std::string& base_url) {
    thread_local std::unordered_map<std::string, std::unique_ptr<dopp::common::HttpClient>> clients;
    auto& c = clients[base_url];
    if (!c) c = std::make_unique<dopp::common::HttpClient>(base_url);
    return *c;
}

constexpr const char* kSagaColumns =
    "saga_id, saga_name, version, current_step, status, payload, state, created_at, updated_at";

SagaInstance instance_from_row(const pqxx::row& row) {
    nlohmann::json j;
    if (!row["state"].is_null()) {
        j = nlohmann::json::parse(row["state"].c_str());
    } else {
        j["saga_id"] = row["saga_id"].as<std::string>();
        j["saga_name"] = row["saga_name"].as<std::string>();
        j["version"] = row["version"].as<int>();
        std::string p = row["payload"].is_null() ? "{}" : row["payload"].c_str();
        j["payload"] = nlohmann::json::parse(p);
        try { j["current_step_index"] = std::stoi(row["current_step"].c_str()); } catch (...) { j["current_step_index"] = 0; }
    }
    j["status"] = row["status"].as<std::string>();   // the column is authoritative
    j["created_at"] = row["created_at"].as<std::string>();
    j["updated_at"] = row["updated_at"].as<std::string>();
    return SagaInstance::from_json(j);
}

} // namespace

SagaOrchestrator::SagaOrchestrator(dopp::common::PgClient& db,
                                   dopp::common::RedisClient& redis,
                                   EventStore& event_store)
    : db_(db), redis_(redis), event_store_(event_store) {
    const char* id = std::getenv("SAGA_ENGINE_ID");
    if (id && *id) {
        engine_id_ = id;   // stable identity (e.g. a StatefulSet pod): a restart frees its own leases at once
    } else {               // unique per process, so replicas can never share an identity
        const char* host = std::getenv("HOSTNAME");
        if (!host || !*host) host = std::getenv("COMPUTERNAME");
        engine_id_ = std::string(host && *host ? host : "engine") + "-" + dopp::common::generate_uuid().substr(0, 6);
    }
    lease_seconds_ = env_int("SAGA_LEASE_SECONDS", 15);
    max_compensation_rounds_ = env_int("SAGA_MAX_COMPENSATION_ROUNDS", 20);
}

SagaOrchestrator::~SagaOrchestrator() { stop_workers(); }

void SagaOrchestrator::register_definition(const SagaDefinition& definition) {
    definitions_[definition.get_name()] = definition;
    spdlog::info("Orchestrator registered definition: {}", definition.get_name());
}

// ---------------------------------------------------------------- submit (API thread)

SubmitResult SagaOrchestrator::submit_saga(const std::string& saga_name, const nlohmann::json& payload,
                                           const std::string& idempotency_key) {
    auto it = definitions_.find(saga_name);
    if (it == definitions_.end()) throw std::runtime_error("Saga definition not found: " + saga_name);

    std::string saga_id = dopp::common::generate_uuid();
    SagaInstance instance(saga_id, saga_name, it->second.get_version(), payload);

    pqxx::work tx(db_.connection());
    if (!idempotency_key.empty()) {
        std::string hash = fnv1a_hex(saga_name + "|" + payload.dump());
        // A concurrent request with the same key blocks here until the first commits, then gets no row.
        auto inserted = tx.exec_params(
            "INSERT INTO common.idempotency_keys "
            "(idempotency_key, request_path, request_hash, response_code, response_body, status, expires_at) "
            "VALUES ($1, $2, $3, 202, jsonb_build_object('saga_id', $4::text), 'COMPLETED', NOW() + INTERVAL '24 hours') "
            // An expired key (not yet purged) is reusable: overwrite it. A live key -> no row -> replay.
            "ON CONFLICT (idempotency_key) DO UPDATE SET request_hash = EXCLUDED.request_hash, "
            "response_body = EXCLUDED.response_body, created_at = NOW(), expires_at = EXCLUDED.expires_at "
            "WHERE common.idempotency_keys.expires_at < NOW() RETURNING 1",
            idempotency_key, "/api/v1/orders", hash, saga_id);
        if (inserted.empty()) {
            auto prev = tx.exec_params(
                "SELECT request_hash, response_body->>'saga_id' FROM common.idempotency_keys WHERE idempotency_key = $1",
                idempotency_key);
            tx.commit();
            if (prev.empty()) throw std::runtime_error("Idempotency key disappeared, retry the request");
            if (prev[0][0].as<std::string>() != hash) {
                throw IdempotencyConflict("Idempotency-Key was already used with a different request body");
            }
            return {prev[0][1].as<std::string>(), true};
        }
    }
    tx.exec_params(
        "INSERT INTO saga.saga_instances (saga_id, saga_name, version, current_step, status, payload, state) "
        "VALUES ($1, $2, $3, '0', 'STARTED', $4::jsonb, $5::jsonb)",
        saga_id, saga_name, instance.get_version(), payload.dump(), instance.to_json().dump());
    tx.commit();   // durable from here: the saga will run even if this process dies now

    wake_cv_.notify_one();
    return {saga_id, false};
}

// ---------------------------------------------------------------- workers

void SagaOrchestrator::start_workers(int count) {
    claim_engine_id(count);       // throws if a live engine already uses this id
    recover_incomplete_sagas();   // safe only now: the id is provably ours
    running_ = true;
    heartbeat_running_ = true;
    heartbeat_ = std::thread(&SagaOrchestrator::heartbeat_loop, this);
    for (int i = 0; i < count; ++i) workers_.emplace_back(&SagaOrchestrator::worker_loop, this, i);
    spdlog::info("Started {} saga workers as {} (lease {}s, heartbeat {}ms)", count, engine_id_, lease_seconds_, kHeartbeatMs);
}

void SagaOrchestrator::stop_workers() {
    if (!running_.exchange(false)) return;
    spdlog::info("Engine {} stopping: no new claims, finishing in-flight sagas", engine_id_);
    wake_cv_.notify_all();
    for (auto& t : workers_) if (t.joinable()) t.join();   // each worker finishes the saga it holds
    workers_.clear();
    heartbeat_running_ = false;
    if (heartbeat_.joinable()) heartbeat_.join();
    try {
        // Anything still leased to us (e.g. interrupted by a DB error) goes back to the queue now instead
        // of after expiry. Deferred compensations keep their lease: it is their back-off timer.
        auto released = db_.execute(
            "UPDATE saga.saga_instances SET lease_owner = NULL, lease_expires_at = NULL "
            "WHERE split_part(lease_owner, '/', 1) = $1 AND status IN ('STARTED', 'RUNNING')", engine_id_);
        db_.execute("DELETE FROM saga.engines WHERE engine_id = $1", engine_id_);
        spdlog::info("Engine {} stopped cleanly ({} lease(s) handed back)", engine_id_, released.affected_rows());
    } catch (const std::exception& e) {
        spdlog::warn("Engine {} shutdown cleanup failed: {} (its leases expire on their own)", engine_id_, e.what());
    }
}

void SagaOrchestrator::claim_engine_id(int workers) {
    // Two live processes sharing an id would free each other's leases on restart. A fresh heartbeat
    // means the id belongs to a live engine: wait for it to go stale (it crashed), else refuse to start.
    db_.execute("DELETE FROM saga.engines WHERE heartbeat_at < NOW() - INTERVAL '1 hour'");
    for (int attempt = 0; attempt < 15; ++attempt) {
        auto res = db_.execute(
            "INSERT INTO saga.engines (engine_id, workers) VALUES ($1, $2) "
            "ON CONFLICT (engine_id) DO UPDATE SET started_at = NOW(), heartbeat_at = NOW(), workers = EXCLUDED.workers "
            "WHERE saga.engines.heartbeat_at < NOW() - make_interval(secs => $3) RETURNING 1",
            engine_id_, workers, kStaleSeconds);
        if (!res.empty()) return;
        if (attempt == 0) spdlog::warn("Engine id {} is held by a live engine; waiting for its heartbeat to stop", engine_id_);
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    throw std::runtime_error("engine id " + engine_id_ + " is in use by another live engine");
}

void SagaOrchestrator::heartbeat_loop() {
    while (heartbeat_running_) {
        try {
            auto beat = db_.execute("UPDATE saga.engines SET heartbeat_at = NOW() WHERE engine_id = $1", engine_id_);
            if (beat.affected_rows() == 0) spdlog::error("Engine {} is no longer registered", engine_id_);
            std::string ids;
            {
                std::lock_guard<std::mutex> lock(active_mutex_);
                for (const auto& id : active_) ids += (ids.empty() ? "" : ",") + id;
            }
            if (!ids.empty()) {
                // GREATEST: never shorten a lease (a deferred compensation's lease is its back-off timer).
                db_.execute(
                    "UPDATE saga.saga_instances SET lease_expires_at = GREATEST(lease_expires_at, NOW() + make_interval(secs => $3)) "
                    "WHERE saga_id = ANY($1::uuid[]) AND split_part(lease_owner, '/', 1) = $2",
                    "{" + ids + "}", engine_id_, lease_seconds_);
            }
        } catch (const std::exception& e) {
            spdlog::warn("Engine {} heartbeat failed: {}", engine_id_, e.what());
        }
        for (int i = 0; i < kHeartbeatMs / 100 && heartbeat_running_; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void SagaOrchestrator::worker_loop(int index) {
    const std::string owner = engine_id_ + "/w" + std::to_string(index);
    try { db_.connection(); } catch (const std::exception& e) {   // open this thread's DB connection now, not on the first saga
        spdlog::warn("[{}] DB not reachable yet: {}", owner, e.what());
    }
    auto next_purge = std::chrono::steady_clock::now();
    while (running_) {
        if (index == 0 && std::chrono::steady_clock::now() >= next_purge) {   // one worker does housekeeping
            purge_expired_idempotency_keys();
            next_purge = std::chrono::steady_clock::now() + std::chrono::minutes(10);
        }
        std::optional<SagaInstance> instance;
        try {
            instance = claim_next(owner);
        } catch (const std::exception& e) {
            spdlog::warn("[{}] claim failed: {}", owner, e.what());
        }
        if (!instance) {   // queue empty: sleep until a submit wakes us, or poll again in 200 ms
            std::unique_lock<std::mutex> lock(wake_mutex_);
            wake_cv_.wait_for(lock, std::chrono::milliseconds(200));
            continue;
        }
        run_claimed(*instance, owner);
    }
}

std::optional<SagaInstance> SagaOrchestrator::claim_next(const std::string& owner) {
    // SKIP LOCKED: concurrent workers (in this or another engine process) never claim the same row.
    auto res = db_.execute(
        std::string("WITH next AS ("
        "  SELECT saga_id FROM saga.saga_instances"
        "  WHERE status IN ('STARTED', 'RUNNING', 'COMPENSATING')"
        "    AND (lease_expires_at IS NULL OR lease_expires_at < NOW())"
        "  ORDER BY created_at LIMIT 1 FOR UPDATE SKIP LOCKED) "
        "UPDATE saga.saga_instances s SET lease_owner = $1, lease_expires_at = NOW() + make_interval(secs => $2) "
        "FROM next WHERE s.saga_id = next.saga_id RETURNING ") +
        "s.saga_id, s.saga_name, s.version, s.current_step, s.status, s.payload, s.state, s.created_at, s.updated_at",
        owner, lease_seconds_);
    if (res.empty()) return std::nullopt;
    return instance_from_row(res[0]);
}

void SagaOrchestrator::run_claimed(SagaInstance& instance, const std::string& owner) {
    const std::string id = instance.get_saga_id();
    t_pending_events.clear();   // drop anything left by an interrupted run on this thread
    { std::lock_guard<std::mutex> lock(active_mutex_); active_.insert(id); }   // heartbeat renews its lease
    try {
        auto it = definitions_.find(instance.get_saga_name());
        if (it == definitions_.end()) throw std::runtime_error("no definition for " + instance.get_saga_name());

        if (instance.get_status() == SagaStatus::COMPENSATING) {
            compensate_saga(instance, it->second, instance.get_current_step_index(), owner);
        } else {
            execute_saga(instance, it->second, owner);
        }
    } catch (const LeaseLost& e) {
        spdlog::warn("[{}] saga {}: {}", owner, id, e.what());
    } catch (const std::exception& e) {
        // e.g. database unavailable: keep the lease as a back-off timer; the saga resumes from its
        // last checkpoint when it expires.
        spdlog::error("[{}] saga {} interrupted: {} (resumes after lease expiry)", owner, id, e.what());
    }
    std::lock_guard<std::mutex> lock(active_mutex_);
    active_.erase(id);
}

// ---------------------------------------------------------------- forward path

void SagaOrchestrator::execute_saga(SagaInstance& instance, const SagaDefinition& definition, const std::string& owner) {
    if (instance.get_status() == SagaStatus::STARTED) {
        // Not persisted on its own: RUNNING is written with the first step's checkpoint. A crash
        // before that leaves the saga STARTED and it simply restarts at step 0 (steps are idempotent).
        SagaStateMachine::transition(instance, SagaStatus::RUNNING);
        emit(instance, "ORCHESTRATOR", "SAGA_STARTED", instance.get_payload());
    } else {
        emit(instance, "ORCHESTRATOR", "SAGA_RESUMED", {{"from_step", instance.get_current_step_index()}, {"worker", owner}});
        spdlog::info("[{}] resuming saga {} at step {}", owner, instance.get_saga_id(), instance.get_current_step_index());
    }

    const auto& steps = definition.get_steps();
    for (int i = instance.get_current_step_index(); i < static_cast<int>(steps.size()); ++i) {
        const auto& step = steps[i];
        instance.set_current_step_index(i);
        emit(instance, step.step_name, "STEP_STARTED", {{"step_index", i}, {"endpoint", step.action_endpoint}});

        StepOutcome outcome = execute_step(instance, step);
        if (outcome == StepOutcome::SUCCESS) {
            emit(instance, step.step_name, "STEP_COMPLETED",
                 instance.get_step_result(step.step_name).value_or(nlohmann::json::object()));
            instance.set_current_step_index(i + 1);
            // Checkpoint: a restart resumes at step i+1. The last step's checkpoint is the COMPLETED write.
            if (i + 1 < static_cast<int>(steps.size())) persist_saga(instance, owner);
            continue;
        }

        bool unknown = outcome == StepOutcome::UNKNOWN;
        emit(instance, step.step_name, "STEP_FAILED", {{"step_index", i}, {"outcome", unknown ? "UNKNOWN" : "REJECTED"}});
        // UNKNOWN: the request may have been applied (timeout, 5xx after retries), so undo it too.
        instance.set_compensate_failed_step(unknown);
        compensate_saga(instance, definition, i, owner);
        return;
    }

    SagaStateMachine::transition(instance, SagaStatus::COMPLETED);
    emit(instance, "ORCHESTRATOR", "SAGA_COMPLETED");
    persist_saga(instance, owner);
    spdlog::info("Saga {} COMPLETED", instance.get_saga_id());
}

StepOutcome SagaOrchestrator::execute_step(SagaInstance& instance, const SagaStepDefinition& step) {
    auto cb = get_circuit_breaker(step.service_url);
    try {
        bool ok = cb->execute([&]() -> bool {
            dopp::common::RetryConfig rcfg;
            rcfg.max_retries = step.max_retries;

            return dopp::common::retry_with_backoff([&]() -> bool {
                auto& client = http_client_for(step.service_url);
                client.set_header("X-Correlation-ID", instance.get_saga_id());

                nlohmann::json req_body = instance.get_payload();
                req_body["order_id"] = instance.get_saga_id();

                auto resp = client.post(step.action_endpoint, req_body);
                if (resp.success()) {
                    instance.add_step_result(step.step_name, resp.to_json());
                    return true;
                }
                // 5xx / no response = transient: throw so retry_with_backoff + circuit breaker kick in.
                if (resp.status == 0 || resp.status >= 500) {
                    emit(instance, step.step_name, "STEP_ATTEMPT_FAILED", {{"http_status", resp.status}});   // visible retries
                    throw std::runtime_error(step.step_name + " transient failure (HTTP " +
                                             std::to_string(resp.status) + ")");
                }
                // 4xx = business rejection: don't retry, record why, let the saga compensate.
                instance.add_step_result(step.step_name,
                    {{"failed", true}, {"outcome", "REJECTED"}, {"http_status", resp.status}, {"response", resp.to_json()}});
                return false;
            }, rcfg, step.step_name);
        });
        return ok ? StepOutcome::SUCCESS : StepOutcome::REJECTED;
    } catch (const std::exception& e) {
        spdlog::error("Step {} outcome UNKNOWN: {}", step.step_name, e.what());
        instance.add_step_result(step.step_name, {{"failed", true}, {"outcome", "UNKNOWN"}, {"error", e.what()}});
        return StepOutcome::UNKNOWN;
    }
}

// ---------------------------------------------------------------- compensation path

void SagaOrchestrator::compensate_saga(SagaInstance& instance, const SagaDefinition& definition,
                                       int failed_step_index, const std::string& owner) {
    if (instance.get_status() != SagaStatus::COMPENSATING) {
        SagaStateMachine::transition(instance, SagaStatus::COMPENSATING);
        instance.begin_compensation(failed_step_index);
        emit(instance, "ORCHESTRATOR", "COMPENSATION_STARTED",
             {{"failed_step_index", failed_step_index}, {"includes_failed_step", instance.compensate_failed_step()}});
        persist_saga(instance, owner);
    }

    // Compensations are idempotent, so a resumed saga simply runs the whole list again.
    int upto = failed_step_index + (instance.compensate_failed_step() ? 1 : 0);
    for (const auto& step : definition.get_compensation_steps(upto)) {
        emit(instance, step.step_name, "COMPENSATION_STEP_STARTED");
        if (execute_compensation(instance, step)) {
            emit(instance, step.step_name, "COMPENSATION_STEP_COMPLETED");
            persist_saga(instance, owner);   // renews the lease
            continue;
        }

        emit(instance, step.step_name, "COMPENSATION_STEP_FAILED", {{"round", instance.compensation_rounds() + 1}});
        instance.bump_compensation_rounds();
        if (instance.compensation_rounds() >= max_compensation_rounds_) {
            SagaStateMachine::transition(instance, SagaStatus::FAILED);   // needs a human
            emit(instance, "ORCHESTRATOR", "SAGA_FAILED", {{"reason", "compensation retries exhausted"}, {"step", step.step_name}});
            persist_saga(instance, owner);
            spdlog::error("Saga {} FAILED: could not compensate {}", instance.get_saga_id(), step.step_name);
            return;
        }
        // Participant still down: park the saga. The lease doubles as the back-off timer.
        int backoff = std::min(60, 1 << std::min(instance.compensation_rounds(), 6));
        emit(instance, "ORCHESTRATOR", "COMPENSATION_DEFERRED", {{"retry_in_s", backoff}, {"step", step.step_name}});
        persist_saga(instance, owner, backoff);
        spdlog::warn("Saga {} compensation deferred {}s ({} unavailable)", instance.get_saga_id(), backoff, step.step_name);
        return;
    }

    SagaStateMachine::transition(instance, SagaStatus::COMPENSATED);
    emit(instance, "ORCHESTRATOR", "SAGA_COMPENSATED");
    persist_saga(instance, owner);
    spdlog::warn("Saga {} COMPENSATED", instance.get_saga_id());
}

bool SagaOrchestrator::execute_compensation(SagaInstance& instance, const SagaStepDefinition& step) {
    // Compensations must eventually succeed (they are idempotent), so retry harder than forward steps.
    dopp::common::RetryConfig rcfg;
    rcfg.max_retries = 5;
    try {
        return dopp::common::retry_with_backoff([&]() -> bool {
            auto& client = http_client_for(step.service_url);
            client.set_header("X-Correlation-ID", instance.get_saga_id());

            nlohmann::json req_body = instance.get_payload();
            req_body["order_id"] = instance.get_saga_id();

            auto resp = client.post(step.compensation_endpoint, req_body);
            if (!resp.success()) {
                emit(instance, step.step_name, "COMPENSATION_ATTEMPT_FAILED", {{"http_status", resp.status}});
                throw std::runtime_error(step.compensation_endpoint + " returned HTTP " + std::to_string(resp.status));
            }
            return true;
        }, rcfg, step.step_name + "-compensation");
    } catch (const std::exception& e) {
        spdlog::error("Compensation for step {} failed: {}", step.step_name, e.what());
        return false;
    }
}

// ---------------------------------------------------------------- persistence

// One transaction per checkpoint: state + lease renewal + the events since the last checkpoint.
// The event log therefore never records something the persisted state doesn't reflect.
void SagaOrchestrator::persist_saga(const SagaInstance& instance, const std::string& owner, int lease_secs) {
    pqxx::work tx(db_.connection());
    auto res = tx.exec_params(
        "UPDATE saga.saga_instances SET status = $1, current_step = $2, state = $3::jsonb, "
        "lease_expires_at = NOW() + make_interval(secs => $4), updated_at = NOW() "
        "WHERE saga_id = $5 AND lease_owner = $6",
        to_string(instance.get_status()),
        std::to_string(instance.get_current_step_index()),
        instance.to_json().dump(),
        lease_secs > 0 ? lease_secs : lease_seconds_,
        instance.get_saga_id(),
        owner);
    if (res.affected_rows() == 0) {
        t_pending_events.clear();   // superseded run: its events must not be logged
        throw LeaseLost("lease lost, another worker owns the saga now");
    }
    event_store_.append_batch(tx, t_pending_events);
    tx.commit();
    t_pending_events.clear();
    cache_saga(instance);
}

void SagaOrchestrator::cache_saga(const SagaInstance& instance) {
    try {
        redis_.set("saga:state:" + instance.get_saga_id(), instance.to_json().dump(), std::chrono::seconds(86400));
    } catch (const std::exception& e) {
        spdlog::warn("Failed to cache saga in Redis: {}", e.what());
    }
}

void SagaOrchestrator::emit(const SagaInstance& instance, const std::string& step, const std::string& type,
                            const nlohmann::json& payload) {
    SagaEvent e;
    e.saga_id = instance.get_saga_id();
    e.step_name = step;
    e.event_type = type;
    e.payload = payload;
    e.created_at = utc_now_micros();   // when it happened, not when it was flushed
    t_pending_events.push_back(std::move(e));   // written by the next persist_saga()
}

// ---------------------------------------------------------------- queries (Postgres is the source of truth)

std::optional<SagaInstance> SagaOrchestrator::get_saga(const std::string& saga_id) {
    try {
        auto res = db_.execute(std::string("SELECT ") + kSagaColumns + " FROM saga.saga_instances WHERE saga_id = $1", saga_id);
        if (!res.empty()) return instance_from_row(res[0]);
    } catch (const std::exception& e) {
        spdlog::warn("get_saga({}) failed: {}", saga_id, e.what());   // includes malformed ids
    }
    return std::nullopt;
}

std::vector<SagaInstance> SagaOrchestrator::list_sagas(const std::string& status_filter, int limit, int offset) {
    std::vector<SagaInstance> list;
    try {
        std::string base = std::string("SELECT ") + kSagaColumns + " FROM saga.saga_instances ";
        pqxx::result res = status_filter.empty()
            ? db_.execute(base + "ORDER BY created_at DESC LIMIT $1 OFFSET $2", limit, offset)
            : db_.execute(base + "WHERE status = $1 ORDER BY created_at DESC LIMIT $2 OFFSET $3", status_filter, limit, offset);
        for (const auto& row : res) list.push_back(instance_from_row(row));
    } catch (const std::exception& e) {
        spdlog::error("Failed to list sagas: {}", e.what());
    }
    return list;
}

void SagaOrchestrator::recover_incomplete_sagas() {
    try {
        // Leases still held by this engine id belong to our previous (crashed) run: free them now
        // instead of waiting for expiry. Other engines' sagas are picked up when their leases expire.
        auto released = db_.execute(
            "UPDATE saga.saga_instances SET lease_owner = NULL, lease_expires_at = NULL "
            "WHERE split_part(lease_owner, '/', 1) = $1 AND status IN ('STARTED', 'RUNNING', 'COMPENSATING')",
            engine_id_);
        auto pending = db_.execute(
            "SELECT COUNT(*) FROM saga.saga_instances WHERE status IN ('STARTED', 'RUNNING', 'COMPENSATING')");
        spdlog::info("Recovery: {} saga(s) pending, {} lease(s) from a previous {} run released",
                     pending[0][0].as<int>(), released.affected_rows(), engine_id_);
    } catch (const std::exception& e) {
        spdlog::warn("Saga recovery scan failed: {}", e.what());
    }
}

nlohmann::json SagaOrchestrator::list_engines() {
    nlohmann::json out = nlohmann::json::array();
    try {
        auto rows = db_.execute(
            "SELECT e.engine_id, e.workers, EXTRACT(EPOCH FROM NOW() - e.started_at)::float8, "
            "EXTRACT(EPOCH FROM NOW() - e.heartbeat_at)::float8, "
            "(SELECT COUNT(*) FROM saga.saga_instances s WHERE split_part(s.lease_owner, '/', 1) = e.engine_id "
            "   AND s.status IN ('STARTED', 'RUNNING', 'COMPENSATING') AND s.lease_expires_at > NOW()) "
            "FROM saga.engines e ORDER BY e.started_at");
        for (const auto& r : rows) {
            const double age = r[3].as<double>();
            out.push_back({{"engine_id", r[0].as<std::string>()}, {"workers", r[1].as<int>()},
                           {"uptime_s", std::lround(r[2].as<double>())}, {"heartbeat_age_s", std::round(age * 10) / 10},
                           {"alive", age < kStaleSeconds}, {"leased_sagas", r[4].as<int>()},
                           {"self", r[0].as<std::string>() == engine_id_}});
        }
    } catch (const std::exception& e) {
        spdlog::error("Failed to list engines: {}", e.what());
    }
    return out;
}

nlohmann::json SagaOrchestrator::get_summary() {
    nlohmann::json summary = nlohmann::json::object();
    try {
        auto res = db_.execute("SELECT status, COUNT(*) as count FROM saga.saga_instances GROUP BY status");
        for (const auto& row : res) summary[row["status"].as<std::string>()] = row["count"].as<int>();
    } catch (const std::exception& e) {
        spdlog::error("Failed to fetch saga summary: {}", e.what());
    }
    return summary;
}

std::shared_ptr<dopp::common::CircuitBreaker> SagaOrchestrator::get_circuit_breaker(const std::string& service_name) {
    std::lock_guard<std::mutex> lock(cb_mutex_);
    auto& cb = circuit_breakers_[service_name];
    if (!cb) cb = std::make_shared<dopp::common::CircuitBreaker>(service_name);
    return cb;
}

} // namespace dopp::saga

namespace dopp::saga {

// Idempotency keys are honoured for 24h (expires_at), then deleted in batches.
void SagaOrchestrator::purge_expired_idempotency_keys() {
    try {
        auto res = db_.execute(
            "DELETE FROM common.idempotency_keys WHERE idempotency_key IN ("
            "  SELECT idempotency_key FROM common.idempotency_keys WHERE expires_at < NOW() LIMIT 10000)");
        if (res.affected_rows() > 0) spdlog::info("Purged {} expired idempotency keys", res.affected_rows());
    } catch (const std::exception& e) {
        spdlog::warn("Idempotency key purge failed: {}", e.what());
    }
}

} // namespace dopp::saga
