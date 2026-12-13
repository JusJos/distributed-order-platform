# Inventory Service — Manages product catalog and stock reservations
add_executable(inventory-service
    src/inventory_service.cpp
    src/main.cpp
)

target_include_directories(inventory-service
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(inventory-service PRIVATE common_lib Crow::Crow)
