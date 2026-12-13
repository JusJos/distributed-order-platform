# ====================================================================================
# Distributed Order Processing Platform (DOPP)
# ====================================================================================
# A production-grade distributed transaction processing system combining a
# Saga Orchestrator Engine with a Double-Entry Ledger, built in C++17.
# ====================================================================================

cmake_minimum_required(VERSION 3.15...3.27)
set(CMAKE_POLICY_VERSION_MINIMUM "3.5")

project(distributed-order-platform
    VERSION 1.0.0
    DESCRIPTION "Distributed Order Processing Platform with Saga Engine and Double-Entry Ledger"
    LANGUAGES CXX
)

# -------------------------------------------------------------------------------------
# C++ Standard Configuration
# -------------------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Export compile_commands.json for VS Code IntelliSense
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

message(STATUS "=== DOPP Build Configuration ===")
message(STATUS "  C++ Standard:  ${CMAKE_CXX_STANDARD}")
message(STATUS "  Build Type:    ${CMAKE_BUILD_TYPE}")
message(STATUS "  Compiler:      ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "================================")

# -------------------------------------------------------------------------------------
# FetchContent — Download and build dependencies automatically
# -------------------------------------------------------------------------------------
include(FetchContent)

# Link third-party deps statically so each service .exe is self-contained
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_SHARED OFF CACHE BOOL "" FORCE)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")   # self-contained binaries (also avoids libstdc++ version skew in Docker)
    # Static C++ runtime: avoids MinGW "32 bit pseudo relocation out of range" crashes under ASLR
    add_link_options(-static-libgcc -static-libstdc++)
endif()

# --- Standalone Asio (Networking dependency for Crow) ---
message(STATUS "Fetching standalone Asio...")
FetchContent_Declare(
    asio
    GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
    GIT_TAG        asio-1-30-2
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(asio)
set(ASIO_INCLUDE_DIR ${asio_SOURCE_DIR}/asio/include CACHE PATH "Asio include dir" FORCE)
include_directories(SYSTEM ${ASIO_INCLUDE_DIR})
add_definitions(-DASIO_STANDALONE)

# --- Crow (HTTP Server Framework) ---
message(STATUS "Fetching Crow (HTTP server)...")
FetchContent_Declare(
    Crow
    GIT_REPOSITORY https://github.com/CrowCpp/Crow.git
    GIT_TAG        v1.2.1
    GIT_SHALLOW    TRUE
)
set(CROW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CROW_BUILD_TESTS OFF CACHE BOOL "" FORCE)

# --- nlohmann/json (JSON Library) ---
message(STATUS "Fetching nlohmann/json...")
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.11.3
    GIT_SHALLOW    TRUE
)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)

# --- spdlog (Logging Library) ---
message(STATUS "Fetching spdlog (logging)...")
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG        v1.14.1
    GIT_SHALLOW    TRUE
)

# --- cpp-httplib (HTTP Client) ---
# Plain HTTP between services: no TLS/compression, so binaries carry no OpenSSL/zlib/brotli runtime deps.
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
message(STATUS "Fetching cpp-httplib (HTTP client)...")
FetchContent_Declare(
    httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG        v0.15.3
    GIT_SHALLOW    TRUE
)

# --- stduuid (UUID Generation) ---
message(STATUS "Fetching stduuid (UUID)...")
FetchContent_Declare(
    stduuid
    GIT_REPOSITORY https://github.com/mariusbancila/stduuid.git
    GIT_TAG        v1.2.3
    GIT_SHALLOW    TRUE
)
set(UUID_BUILD_TESTS OFF CACHE BOOL "" FORCE)

# --- hiredis (Redis C client) ---
message(STATUS "Fetching hiredis (Redis C client)...")
FetchContent_Declare(
    hiredis
    GIT_REPOSITORY https://github.com/redis/hiredis.git
    GIT_TAG        v1.2.0
    GIT_SHALLOW    TRUE
)
set(DISABLE_TESTS ON CACHE BOOL "" FORCE)

# --- redis-plus-plus (Redis C++ client) ---
message(STATUS "Fetching redis-plus-plus (Redis C++ client)...")
FetchContent_Declare(
    redis_pp
    GIT_REPOSITORY https://github.com/sewenew/redis-plus-plus.git
    GIT_TAG        1.3.13
    GIT_SHALLOW    TRUE
)
set(REDIS_PLUS_PLUS_BUILD_TEST OFF CACHE BOOL "" FORCE)

# --- libpqxx (PostgreSQL C++ client) ---
message(STATUS "Fetching libpqxx (PostgreSQL client)...")
if(WIN32)
    # Point PG_ROOT at any PostgreSQL install (EDB installer or portable zip): -DPG_ROOT=...
    set(PG_ROOT "C:/Program Files/PostgreSQL/18" CACHE PATH "PostgreSQL install root")
    # Link the import library (not the DLL): direct DLL linking makes MinGW emit 32-bit
    # pseudo-relocations that crash once ASLR loads libpq.dll >2GB away.
    set(PostgreSQL_LIBRARY "${PG_ROOT}/lib/libpq.lib" CACHE FILEPATH "PostgreSQL library" FORCE)
    set(PostgreSQL_LIBRARIES "${PG_ROOT}/lib/libpq.lib" CACHE FILEPATH "PostgreSQL libraries" FORCE)
    set(PostgreSQL_INCLUDE_DIR "${PG_ROOT}/include" CACHE PATH "PostgreSQL headers" FORCE)
    set(PostgreSQL_TYPE_INCLUDE_DIR "${PG_ROOT}/include/server" CACHE PATH "PostgreSQL type headers" FORCE)
endif()
FetchContent_Declare(
    libpqxx
    GIT_REPOSITORY https://github.com/jtv/libpqxx.git
    GIT_TAG        7.10.0
    GIT_SHALLOW    TRUE
)
set(SKIP_BUILD_TEST ON CACHE BOOL "" FORCE)
set(BUILD_TEST OFF CACHE BOOL "" FORCE)

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/include")
FetchContent_MakeAvailable(hiredis)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/hiredis_inc/hiredis")
file(COPY "${hiredis_SOURCE_DIR}/hiredis.h" DESTINATION "${CMAKE_BINARY_DIR}/hiredis_inc/hiredis")
file(COPY "${hiredis_SOURCE_DIR}/read.h" DESTINATION "${CMAKE_BINARY_DIR}/hiredis_inc/hiredis")
file(COPY "${hiredis_SOURCE_DIR}/sds.h" DESTINATION "${CMAKE_BINARY_DIR}/hiredis_inc/hiredis")
file(COPY "${hiredis_SOURCE_DIR}/async.h" DESTINATION "${CMAKE_BINARY_DIR}/hiredis_inc/hiredis")
set(HIREDIS_HEADER "${CMAKE_BINARY_DIR}/hiredis_inc" CACHE PATH "hiredis header" FORCE)
set(HIREDIS_LIB "hiredis" CACHE STRING "hiredis lib" FORCE)
include_directories(SYSTEM "${CMAKE_BINARY_DIR}/hiredis_inc" ${hiredis_SOURCE_DIR})

FetchContent_MakeAvailable(
    Crow
    nlohmann_json
    spdlog
    httplib
    stduuid
    redis_pp
    libpqxx
)

# -------------------------------------------------------------------------------------
# Project Subdirectories
# -------------------------------------------------------------------------------------
add_subdirectory(common)
add_subdirectory(saga-engine)
add_subdirectory(services/inventory)
add_subdirectory(services/payment)
add_subdirectory(services/shipping)
add_subdirectory(services/notification)

# Load generator used by scripts/load_test.ps1
add_executable(dopp-loadgen tools/loadgen/main.cpp)
target_link_libraries(dopp-loadgen PRIVATE common_lib)
