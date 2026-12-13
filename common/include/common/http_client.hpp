#pragma once
// ====================================================================================
// HTTP Client — Service-to-service communication wrapper
// ====================================================================================
// In a microservices architecture, services communicate via HTTP REST calls.
// The Saga Orchestrator uses this client to call participant services:
//   saga-engine → POST http://inventory-service:8081/inventory/reserve
//   saga-engine → POST http://payment-service:8082/payment/charge
//
// This wrapper around cpp-httplib adds:
//   - Automatic JSON serialization/deserialization
//   - Correlation ID propagation (for distributed tracing)
//   - Configurable timeouts
//   - Structured response objects
// ====================================================================================

#include <string>
#include <map>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

// cpp-httplib: single-header HTTP client. Plain HTTP only (do NOT define CPPHTTPLIB_OPENSSL_SUPPORT,
// httplib tests it with #ifdef, so even "0" would switch TLS on and require OpenSSL).
#include <httplib.h>

namespace dopp::common {

using json = nlohmann::json;

/// Structured HTTP response with helper methods.
struct HttpResponse {
    int status = 0;            ///< HTTP status code (200, 404, 500, etc.)
    std::string body;          ///< Raw response body
    bool timed_out = false;    ///< True if request timed out
    std::string error_message; ///< Error description if request failed

    /// Check if the response indicates success (2xx status code).
    bool success() const {
        return status >= 200 && status < 300;
    }

    /// Parse response body as JSON.
    /// @throws nlohmann::json::parse_error if body is not valid JSON
    json to_json() const {
        if (body.empty()) return json::object();
        return json::parse(body);
    }
};

/// HTTP client for making REST API calls to other microservices.
///
/// Usage:
///   HttpClient client("localhost", 8081);
///   auto resp = client.post("/inventory/reserve", {{"product_id", "abc"}, {"quantity", 2}});
///   if (resp.success()) {
///       auto data = resp.to_json();
///   }
class HttpClient {
public:
    /// Create an HTTP client targeting a specific service.
    /// @param host  Service hostname (e.g., "inventory-service" or "localhost")
    /// @param port  Service port (e.g., 8081)
    HttpClient(const std::string& host, int port);

    /// Create from a URL string (e.g., "http://inventory-service:8081")
    explicit HttpClient(const std::string& base_url);

    ~HttpClient() = default;

    // ---- HTTP Methods ----

    /// Send a POST request with JSON body.
    HttpResponse post(const std::string& path, const json& body);

    /// Send a GET request.
    HttpResponse get(const std::string& path);

    /// Send a PUT request with JSON body.
    HttpResponse put(const std::string& path, const json& body);

    /// Send a DELETE request.
    HttpResponse delete_request(const std::string& path);

    // ---- Configuration ----

    /// Set request timeout in seconds.
    void set_timeout(int seconds);

    /// Add a header to all subsequent requests.
    /// Used for correlation IDs: client.set_header("X-Correlation-ID", saga_id);
    void set_header(const std::string& key, const std::string& value);

private:
    std::unique_ptr<httplib::Client> client_;
    std::map<std::string, std::string> default_headers_;

    /// Apply default headers to the client before each request.
    void apply_headers();

    /// Convert httplib result to our HttpResponse structure.
    HttpResponse make_response(const httplib::Result& result);
};

} // namespace dopp::common
