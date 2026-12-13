#pragma once
// ====================================================================================
// Saga State Machine — Enforces valid state transitions
// ====================================================================================
// A state machine ensures sagas can only transition between VALID states.
// This prevents bugs like a COMPLETED saga accidentally going back to RUNNING.
// ====================================================================================

#include <saga/saga_instance.hpp>
#include <vector>
#include <string>

namespace dopp::saga {

class SagaStateMachine {
public:
    /// Check if a state transition is allowed.
    static bool is_valid_transition(SagaStatus from, SagaStatus to);

    /// Get all valid target states from a given state.
    static std::vector<SagaStatus> get_valid_transitions(SagaStatus from);

    /// Check if a state is terminal (no further transitions possible).
    static bool is_terminal_state(SagaStatus status);

    /// Perform a validated state transition on a saga instance.
    /// Throws if the transition is invalid.
    static void transition(SagaInstance& instance, SagaStatus new_status);
};

} // namespace dopp::saga
