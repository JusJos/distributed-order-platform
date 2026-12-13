// ====================================================================================
// Circuit Breaker — Implementation
// ====================================================================================
#include <common/circuit_breaker.hpp>

namespace dopp::common {

CircuitBreaker::CircuitBreaker(const std::string& name, CircuitBreakerConfig config)
    : name_(name), config_(config) {
    spdlog::info("Circuit breaker '{}' initialized (threshold={}, timeout={}s)",
                 name_, config_.failure_threshold, config_.open_duration.count());
}

void CircuitBreaker::record_success() {
    std::lock_guard<std::mutex> lock(mutex_);

    switch (state_) {
        case CircuitState::HALF_OPEN:
            success_count_++;
            spdlog::debug("Circuit '{}' HALF_OPEN success {}/{}",
                         name_, success_count_, config_.success_threshold_in_half_open);
            if (success_count_ >= config_.success_threshold_in_half_open) {
                // Enough successes in half-open — close the circuit
                state_ = CircuitState::CLOSED;
                failure_count_ = 0;
                success_count_ = 0;
                spdlog::info("Circuit '{}' transitioned HALF_OPEN → CLOSED (recovered!)", name_);
            }
            break;

        case CircuitState::CLOSED:
            // Reset failure count on success (consecutive failure tracking)
            failure_count_ = 0;
            break;

        default:
            break;
    }
}

void CircuitBreaker::record_failure() {
    std::lock_guard<std::mutex> lock(mutex_);
    last_failure_time_ = std::chrono::steady_clock::now();

    switch (state_) {
        case CircuitState::CLOSED:
            failure_count_++;
            spdlog::debug("Circuit '{}' failure {}/{}", name_, failure_count_,
                         config_.failure_threshold);
            if (failure_count_ >= config_.failure_threshold) {
                state_ = CircuitState::OPEN;
                spdlog::warn("Circuit '{}' transitioned CLOSED → OPEN after {} failures",
                            name_, failure_count_);
            }
            break;

        case CircuitState::HALF_OPEN:
            // Any failure in half-open sends us back to open
            state_ = CircuitState::OPEN;
            success_count_ = 0;
            spdlog::warn("Circuit '{}' transitioned HALF_OPEN → OPEN (test request failed)",
                        name_);
            break;

        default:
            break;
    }
}

bool CircuitBreaker::is_call_permitted() {
    // Must be called with mutex held
    switch (state_) {
        case CircuitState::CLOSED:
            return true;

        case CircuitState::OPEN:
            // Check if enough time has passed to try again
            try_transition_to_half_open();
            return state_ == CircuitState::HALF_OPEN;

        case CircuitState::HALF_OPEN:
            return true;

        default:
            return false;
    }
}

void CircuitBreaker::try_transition_to_half_open() {
    // Must be called with mutex held
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        now - last_failure_time_);

    if (elapsed >= config_.open_duration) {
        state_ = CircuitState::HALF_OPEN;
        success_count_ = 0;
        spdlog::info("Circuit '{}' transitioned OPEN → HALF_OPEN (testing recovery after {}s)",
                    name_, elapsed.count());
    }
}

CircuitState CircuitBreaker::get_state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

std::string CircuitBreaker::get_name() const {
    return name_;
}

int CircuitBreaker::get_failure_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return failure_count_;
}

int CircuitBreaker::get_success_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return success_count_;
}

void CircuitBreaker::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = CircuitState::CLOSED;
    failure_count_ = 0;
    success_count_ = 0;
    spdlog::info("Circuit '{}' manually reset to CLOSED", name_);
}

nlohmann::json CircuitBreaker::to_json() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return {
        {"name", name_},
        {"state", to_string(state_)},
        {"failure_count", failure_count_},
        {"success_count", success_count_},
        {"config", {
            {"failure_threshold", config_.failure_threshold},
            {"success_threshold", config_.success_threshold_in_half_open},
            {"open_duration_seconds", config_.open_duration.count()}
        }}
    };
}

} // namespace dopp::common
