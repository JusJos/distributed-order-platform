# Notification Service — Sends order confirmations and alerts
add_executable(notification-service
    src/notification_service.cpp
    src/main.cpp
)

target_include_directories(notification-service
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(notification-service PRIVATE common_lib Crow::Crow)
