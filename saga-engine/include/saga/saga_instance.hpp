#pragma once
// ====================================================================================
// Saga Instance — Runtime state of a single saga execution
// ====================================================================================

#include <string>
#include <optional>
#include <chrono>
#include <ctime>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace dopp::saga {

/// All possible states of a saga execution.
enum class SagaStatus {
    STARTED,       ///< Saga created but not yet executing
    RUNNING,       ///< Actively executing forward steps
    COMPLETED,     ///< All steps succeeded (terminal)
    COMPENSATING,  ///< A step failed, running compensations in reverse
    COMPENSATED,   ///< All compensations succeeded (terminal)
    FAILED,        ///< Compensation failed — needs manual intervention (terminal)
    TIMED_OUT      ///< Saga exceeded its timeout (terminal)
};

inline std::string to_string(SagaStatus status) {
    switch (status) {
        case SagaStatus::STARTED:       return "STARTED";
        case SagaStatus::RUNNING:       return "RUNNING";
        case SagaStatus::COMPLETED:     return "COMPLETED";
        case SagaStatus::COMPENSATING:  return "COMPENSATING";
        case SagaStatus::COMPENSATED:   return "COMPENSATED";
        case SagaStatus::FAILED:        return "FAILED";
        case SagaStatus::TIMED_OUT:     return "TIMED_OUT";
        default: return "UNKNOWN";
    }
}

inline SagaStatus saga_status_from_string(const std::string& str) {
    if (str == "STARTED")      return SagaStatus::STARTED;
    if (str == "RUNNING")      return SagaStatus::RUNNING;
    if (str == "COMPLETED")    return SagaStatus::COMPLETED;
    if (str == "COMPENSATING") return SagaStatus::COMPENSATING;
    if (str == "COMPENSATED")  return SagaStatus::COMPENSATED;
    if (str == "FAILED")       return SagaStatus::FAILED;
    if (str == "TIMED_OUT")    return SagaStatus::TIMED_OUT;
    throw std::runtime_error("Unknown saga status: " + str);
}

/// Tracks the runtime state of a single saga execution.
class SagaInstance {
public:
    SagaInstance() = default;

    SagaInstance(std::string saga_id, std::string saga_name, int version,
                nlohmann::json payload)
        : saga_id_(std::move(saga_id))
        , saga_name_(std::move(saga_name))
        , version_(version)
        , payload_(std::move(payload)) {
        auto now = std::chrono::system_clock::now();
        auto time_t = std::chrono::system_clock::to_time_t(now);
        char buf[64];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", utc(time_t));
        created_at_ = buf;
        updated_at_ = buf;
    }

    // Getters
    const std::string& get_saga_id() const { return saga_id_; }
    const std::string& get_saga_name() const { return saga_name_; }
    int get_version() const { return version_; }
    SagaStatus get_status() const { return status_; }
    int get_current_step_index() const { return current_step_index_; }
    const nlohmann::json& get_payload() const { return payload_; }
    const nlohmann::json& get_step_results() const { return step_results_; }

    // State management
    void set_status(SagaStatus status) {
        status_ = status;
        touch();
    }

    void set_current_step_index(int index) {
        current_step_index_ = index;
        touch();
    }

    void advance_step() {
        current_step_index_++;
        touch();
    }

    void begin_compensation(int failed_at) {
        status_ = SagaStatus::COMPENSATING;
        current_step_index_ = failed_at;
        touch();
    }

    /// True when the failed step may have taken effect (timeout / 5xx after retries), so it is compensated as well.
    bool compensate_failed_step() const { return compensate_failed_step_; }
    void set_compensate_failed_step(bool v) { compensate_failed_step_ = v; touch(); }
    int compensation_rounds() const { return compensation_rounds_; }
    void bump_compensation_rounds() { ++compensation_rounds_; touch(); }

    void mark_completed() { set_status(SagaStatus::COMPLETED); }
    void mark_failed() { set_status(SagaStatus::FAILED); }
    void mark_compensated() { set_status(SagaStatus::COMPENSATED); }

    // Step results
    void add_step_result(const std::string& step_name, const nlohmann::json& result) {
        step_results_[step_name] = result;
        touch();
    }

    std::optional<nlohmann::json> get_step_result(const std::string& step_name) const {
        if (step_results_.contains(step_name)) {
            return step_results_[step_name];
        }
        return std::nullopt;
    }

    // Serialization
    nlohmann::json to_json() const {
        return {
            {"saga_id", saga_id_},
            {"saga_name", saga_name_},
            {"version", version_},
            {"status", to_string(status_)},
            {"current_step_index", current_step_index_},
            {"payload", payload_},
            {"step_results", step_results_},
            {"compensate_failed_step", compensate_failed_step_},
            {"compensation_rounds", compensation_rounds_},
            {"created_at", created_at_},
            {"updated_at", updated_at_}
        };
    }

    static SagaInstance from_json(const nlohmann::json& j) {
        SagaInstance instance;
        instance.saga_id_ = j.at("saga_id").get<std::string>();
        instance.saga_name_ = j.at("saga_name").get<std::string>();
        instance.version_ = j.at("version").get<int>();
        instance.status_ = saga_status_from_string(j.at("status").get<std::string>());
        instance.current_step_index_ = j.value("current_step_index", 0);
        instance.payload_ = j.value("payload", nlohmann::json::object());
        instance.step_results_ = j.value("step_results", nlohmann::json::object());
        instance.compensate_failed_step_ = j.value("compensate_failed_step", false);
        instance.compensation_rounds_ = j.value("compensation_rounds", 0);
        instance.created_at_ = j.value("created_at", "");
        instance.updated_at_ = j.value("updated_at", "");
        return instance;
    }

private:
    std::string saga_id_;
    std::string saga_name_;
    int version_ = 1;
    SagaStatus status_ = SagaStatus::STARTED;
    int current_step_index_ = 0;
    nlohmann::json payload_;
    nlohmann::json step_results_ = nlohmann::json::object();
    bool compensate_failed_step_ = false;  // failed step had an UNKNOWN outcome: undo it too
    int compensation_rounds_ = 0;          // deferred compensation attempts so far
    std::string created_at_;
    std::string updated_at_;

    // Thread-safe gmtime (std::gmtime returns a shared static buffer on POSIX).
    static const std::tm* utc(std::time_t t) {
        thread_local std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &t);
#else
        gmtime_r(&t, &tm);
#endif
        return &tm;
    }
    void touch() {
        auto now = std::chrono::system_clock::now();
        auto time_t = std::chrono::system_clock::to_time_t(now);
        char buf[64];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", utc(time_t));
        updated_at_ = buf;
    }
};

} // namespace dopp::saga
