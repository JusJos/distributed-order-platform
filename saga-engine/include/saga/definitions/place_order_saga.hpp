#pragma once
// ====================================================================================
// PlaceOrder Saga Workflow Definition
// ====================================================================================

#include <saga/saga_definition.hpp>
#include <common/config.hpp>

namespace dopp::saga::definitions {

SagaDefinition create_place_order_saga(const dopp::common::ServiceConfig& config);

} // namespace dopp::saga::definitions
