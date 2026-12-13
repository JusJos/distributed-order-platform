#pragma once
// ====================================================================================
// Saga Orchestrator: central coordinator for distributed transactions
// ====================================================================================
//
// Durable, asynchronous execution:
//   submit_saga()  writes the saga (and its Idempotency-Key) in ONE Postgres transaction and
//                  returns at once (HTTP 202). Postgres is the queue: nothing is lost on a crash.
//   workers        claim runnable sagas with FOR UPDATE SKIP LOCKED and hold a time-limited
//                  lease. Every state change is persisted under that lease, so a crashed engine's
//                  sagas are resumed from the last completed step by any worker once it expires.
//   participants   are idempotent per order and fenced after compensation, so re-delivering a
//                  step after a crash or a lost lease is safe (at-least-once -> effectively-once).

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <nlohmann/json.hpp>

#include <saga/saga_definition.hpp>
#include <saga/saga_instance.hpp>
#include <saga/event_store.hpp>

#include <common/pg_client.hpp>
#include <common/redis_client.hpp>
#include <common/http_client.hpp>
#include <common/circuit_breaker.hpp>

namespace dopp::saga {

/// Same Idempotency-Key sent again with a different request body (HTTP 409).
struct IdempotencyConflict : std::runtime_error { using std::runtime_error::runtime_error; };

/// Another worker took over this saga (our lease expired): stop touching it.
struct LeaseLost : std::runtime_error { using std::runtime_error::runtime_error; };

struct SubmitResult {
    std::string saga_id;
    bool replayed = false;   ///< true: Idempotency-Key seen before, this is the original saga
};

/// Outcome of one forward step.
enum class StepOutcome {
    SUCCESS,    ///< 2xx
    REJECTED,   ///< 4xx: participant said no, nothing happened there
    UNKNOWN     ///< retries exhausted / circuit open: it may or may not have happened
};

class SagaOrchestrator {
public:
    SagaOrchestrator(dopp::common::PgClient& db,
                     dopp::common::RedisClient& redis,
                     EventStore& event_store);
    ~SagaOrchestrator();

    void register_definition(const SagaDefinition& definition);

    /// Durably enqueue a saga. Never runs a step on the caller's thread.
    SubmitResult submit_saga(const std::string& saga_name, const nlohmann::json& payload,
                             const std::string& idempotency_key = "");

    /// Register this engine (refusing an id a live engine holds), release leases from this id's
    /// previous run, then start the workers and the heartbeat. Throws if the id stays taken.
    void start_workers(int count);
    /// Graceful stop: no new claims, finish in-flight sagas, hand back leases, deregister.
    void stop_workers();
    const std::string& engine_id() const { return engine_id_; }
    /// Engines registered in the shared database, with liveness and in-flight saga counts.
    nlohmann::json list_engines();

    std::optional<SagaInstance> get_saga(const std::string& saga_id);
    std::vector<SagaInstance> list_sagas(const std::string& status_filter = "", int limit = 20, int offset = 0);
    nlohmann::json get_summary();

private:
    dopp::common::PgClient& db_;
    dopp::common::RedisClient& redis_;
    EventStore& event_store_;

    std::unordered_map<std::string, SagaDefinition> definitions_;

    std::mutex cb_mutex_;
    std::unordered_map<std::string, std::shared_ptr<dopp::common::CircuitBreaker>> circuit_breakers_;

    std::string engine_id_;
    int lease_seconds_ = 15;
    int max_compensation_rounds_ = 20;
    std::atomic<bool> running_{false};
    std::vector<std::thread> workers_;
    std::mutex wake_mutex_;
    std::condition_variable wake_cv_;

    // Heartbeat: proves this engine is alive and renews the leases of sagas it is executing,
    // so leases can be short (fast failover) without expiring under a slow step.
    std::thread heartbeat_;
    std::atomic<bool> heartbeat_running_{false};
    std::mutex active_mutex_;
    std::unordered_set<std::string> active_;   // saga ids currently executing on this engine

    void claim_engine_id(int workers);
    void recover_incomplete_sagas();
    void heartbeat_loop();

    void worker_loop(int index);
    void purge_expired_idempotency_keys();
    std::optional<SagaInstance> claim_next(const std::string& owner);
    void run_claimed(SagaInstance& instance, const std::string& owner);

    void execute_saga(SagaInstance& instance, const SagaDefinition& definition, const std::string& owner);
    StepOutcome execute_step(SagaInstance& instance, const SagaStepDefinition& step);
    void compensate_saga(SagaInstance& instance, const SagaDefinition& definition, int failed_step_index,
                         const std::string& owner);
    bool execute_compensation(SagaInstance& instance, const SagaStepDefinition& step);

    /// Write state + renew the lease. Throws LeaseLost if another worker owns the saga now.
    void persist_saga(const SagaInstance& instance, const std::string& owner, int lease_secs = -1);
    void cache_saga(const SagaInstance& instance);
    void emit(const SagaInstance& instance, const std::string& step, const std::string& type,
              const nlohmann::json& payload = nlohmann::json::object());

    std::shared_ptr<dopp::common::CircuitBreaker> get_circuit_breaker(const std::string& service_name);
};

} // namespace dopp::saga
