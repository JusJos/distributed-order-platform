# Payment Service — Processes charges/refunds with double-entry ledger
add_executable(payment-service
    src/payment_service.cpp
    src/ledger.cpp
    src/main.cpp
)

target_include_directories(payment-service
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(payment-service PRIVATE common_lib Crow::Crow)
