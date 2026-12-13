// ====================================================================================
// Saga State Machine — Implementation
// ====================================================================================
#include <saga/saga_state_machine.hpp>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <map>

namespace dopp::saga {

// State transition map — defines ALL valid transitions
static const std::map<SagaStatus, std::vector<SagaStatus>> TRANSITION_MAP = {
    {SagaStatus::STARTED,      {SagaStatus::RUNNING}},
    {SagaStatus::RUNNING,      {SagaStatus::COMPLETED, SagaStatus::COMPENSATING,
                                SagaStatus::TIMED_OUT, SagaStatus::FAILED}},
    {SagaStatus::COMPENSATING, {SagaStatus::COMPENSATED, SagaStatus::FAILED}},
    // Terminal states — no outgoing transitions
    {SagaStatus::COMPLETED,    {}},
    {SagaStatus::COMPENSATED,  {}},
    {SagaStatus::FAILED,       {}},
    {SagaStatus::TIMED_OUT,    {}},
};

bool SagaStateMachine::is_valid_transition(SagaStatus from, SagaStatus to) {
    auto it = TRANSITION_MAP.find(from);
    if (it == TRANSITION_MAP.end()) return false;

    const auto& valid_targets = it->second;
    return std::find(valid_targets.begin(), valid_targets.end(), to) != valid_targets.end();
}

std::vector<SagaStatus> SagaStateMachine::get_valid_transitions(SagaStatus from) {
    auto it = TRANSITION_MAP.find(from);
    if (it == TRANSITION_MAP.end()) return {};
    return it->second;
}

bool SagaStateMachine::is_terminal_state(SagaStatus status) {
    return status == SagaStatus::COMPLETED ||
           status == SagaStatus::COMPENSATED ||
           status == SagaStatus::FAILED ||
           status == SagaStatus::TIMED_OUT;
}

void SagaStateMachine::transition(SagaInstance& instance, SagaStatus new_status) {
    SagaStatus current = instance.get_status();

    if (!is_valid_transition(current, new_status)) {
        std::string msg = "Invalid saga state transition: " +
                          to_string(current) + " → " + to_string(new_status) +
                          " (saga: " + instance.get_saga_id() + ")";
        spdlog::error("{}", msg);
        throw std::runtime_error(msg);
    }

    spdlog::info("Saga {} state transition: {} → {}",
                instance.get_saga_id(), to_string(current), to_string(new_status));
    instance.set_status(new_status);
}

} // namespace dopp::saga
