# ====================================================================================
# Common Library — Shared utilities used by all microservices
# ====================================================================================

add_library(common_lib STATIC
    src/pg_client.cpp
    src/redis_client.cpp
    src/http_client.cpp
    src/circuit_breaker.cpp
    src/retry.cpp
    src/idempotency.cpp
)

# Make headers available as: #include <common/logger.hpp>
target_include_directories(common_lib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${redis_pp_BINARY_DIR}/src
        ${redis_pp_SOURCE_DIR}/src
)

# Link all dependencies this library needs
target_link_libraries(common_lib
    PUBLIC
        nlohmann_json::nlohmann_json
        spdlog::spdlog
        httplib::httplib
        stduuid
        pqxx
        redis++_static
        hiredis::hiredis
)

if(WIN32)
    target_link_libraries(common_lib PUBLIC ${PostgreSQL_LIBRARY} ws2_32 secur32 wldap32 crypt32 shlwapi)
endif()
