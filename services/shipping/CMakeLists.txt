# Shipping Service — Manages shipment scheduling and tracking
add_executable(shipping-service
    src/shipping_service.cpp
    src/main.cpp
)

target_include_directories(shipping-service
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(shipping-service PRIVATE common_lib Crow::Crow)
