#pragma once
// ====================================================================================
// Saga Definition — The blueprint/template for a distributed transaction
// ====================================================================================
// A Saga is a sequence of local transactions where each step has:
//   - An ACTION (the forward operation, e.g., "reserve inventory")
//   - A COMPENSATION (the undo operation, e.g., "release inventory")
//
// The SagaDefinition describes WHAT steps to run and WHERE.
// The SagaInstance tracks the runtime STATE of one execution.
//
// Think of SagaDefinition as a recipe and SagaInstance as actually cooking the dish.
// ====================================================================================

#include <string>
#include <vector>
#include <chrono>
#include <algorithm>

namespace dopp::saga {

/// Describes one step in a saga workflow.
struct SagaStepDefinition {
    std::string step_name;              ///< e.g., "RESERVE_INVENTORY"
    std::string service_url;            ///< e.g., "http://inventory-service:8081"
    std::string action_endpoint;        ///< e.g., "/inventory/reserve"
    std::string compensation_endpoint;  ///< e.g., "/inventory/release"
    std::chrono::seconds timeout{10};   ///< HTTP call timeout
    int max_retries{3};                 ///< Retry attempts before failing
    bool is_compensatable{true};        ///< Some steps can't be undone (e.g., notifications)
};

/// Defines a complete saga workflow (the "recipe").
///
/// Example — PlaceOrder saga has 4 steps:
///   1. Reserve Inventory  (compensate: Release Inventory)
///   2. Process Payment    (compensate: Refund Payment)
///   3. Schedule Shipping  (compensate: Cancel Shipment)
///   4. Send Notification  (no compensation — can't unsend an email)
class SagaDefinition {
public:
    SagaDefinition() = default;

    SagaDefinition(std::string name, int version)
        : name_(std::move(name)), version_(version) {}

    void add_step(SagaStepDefinition step) {
        steps_.push_back(std::move(step));
    }

    const std::string& get_name() const { return name_; }
    int get_version() const { return version_; }
    const std::vector<SagaStepDefinition>& get_steps() const { return steps_; }
    std::chrono::seconds get_timeout() const { return timeout_; }
    void set_timeout(std::chrono::seconds timeout) { timeout_ = timeout; }

    /// Get the compensation steps to execute when step at failed_step_index fails.
    /// Returns steps in REVERSE order from index (failed_step_index - 1) down to 0,
    /// but ONLY if the step is compensatable.
    ///
    /// DESIGN INSIGHT: Compensation runs in reverse because later steps depend on
    /// earlier ones. If payment was charged and then shipping fails, we need to
    /// refund payment FIRST, then release inventory — reverse order of execution.
    std::vector<SagaStepDefinition> get_compensation_steps(int failed_step_index) const {
        std::vector<SagaStepDefinition> compensation_steps;

        // Walk backwards from the step BEFORE the failure
        for (int i = failed_step_index - 1; i >= 0; --i) {
            if (steps_[i].is_compensatable) {
                compensation_steps.push_back(steps_[i]);
            }
        }

        return compensation_steps;
    }

private:
    std::string name_;
    int version_ = 1;
    std::vector<SagaStepDefinition> steps_;
    std::chrono::seconds timeout_{300};  ///< Overall saga timeout (5 minutes default)
};

} // namespace dopp::saga
