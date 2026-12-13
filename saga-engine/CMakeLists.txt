# Saga Engine — The core orchestrator that coordinates distributed transactions
add_executable(saga-engine
    src/main.cpp
    src/event_store.cpp
    src/saga_state_machine.cpp
    src/saga_orchestrator.cpp
    src/saga_registry.cpp
    src/definitions/place_order_saga.cpp
)

target_include_directories(saga-engine
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(saga-engine
    PRIVATE
        common_lib
        Crow::Crow
)
