// ====================================================================================
// PlaceOrder Saga Workflow Definition — Implementation
// ====================================================================================

#include <saga/definitions/place_order_saga.hpp>

namespace dopp::saga::definitions {

SagaDefinition create_place_order_saga(const dopp::common::ServiceConfig& config) {
    SagaDefinition saga("place_order", 1);
    saga.set_timeout(std::chrono::seconds(300));

    // Step 1: Reserve Inventory
    SagaStepDefinition step1;
    step1.step_name = "RESERVE_INVENTORY";
    step1.service_url = config.inventory_service_url;
    step1.action_endpoint = "/inventory/reserve";
    step1.compensation_endpoint = "/inventory/release";
    step1.timeout = std::chrono::seconds(10);
    step1.max_retries = 3;
    step1.is_compensatable = true;
    saga.add_step(step1);

    // Step 2: Process Payment
    SagaStepDefinition step2;
    step2.step_name = "PROCESS_PAYMENT";
    step2.service_url = config.payment_service_url;
    step2.action_endpoint = "/payment/charge";
    step2.compensation_endpoint = "/payment/refund";
    step2.timeout = std::chrono::seconds(15);
    step2.max_retries = 2;
    step2.is_compensatable = true;
    saga.add_step(step2);

    // Step 3: Schedule Shipping
    SagaStepDefinition step3;
    step3.step_name = "SCHEDULE_SHIPPING";
    step3.service_url = config.shipping_service_url;
    step3.action_endpoint = "/shipping/schedule";
    step3.compensation_endpoint = "/shipping/cancel";
    step3.timeout = std::chrono::seconds(10);
    step3.max_retries = 3;
    step3.is_compensatable = true;
    saga.add_step(step3);

    // Step 4: Send Notification
    SagaStepDefinition step4;
    step4.step_name = "SEND_NOTIFICATION";
    step4.service_url = config.notification_service_url;
    step4.action_endpoint = "/notification/send";
    step4.compensation_endpoint = "/notification/void";
    step4.timeout = std::chrono::seconds(5);
    step4.max_retries = 2;
    step4.is_compensatable = false; // Cannot un-send an email/SMS
    saga.add_step(step4);

    return saga;
}

} // namespace dopp::saga::definitions
