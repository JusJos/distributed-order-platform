// ====================================================================================
// HTTP Client — Implementation
// ====================================================================================
#include <common/http_client.hpp>
#include <spdlog/spdlog.h>
#include <regex>

namespace dopp::common {

HttpClient::HttpClient(const std::string& host, int port) {
    std::string addr = host + ":" + std::to_string(port);
    client_ = std::make_unique<httplib::Client>(addr);
    client_->set_connection_timeout(5);
    client_->set_read_timeout(10);
    client_->set_write_timeout(5);
    client_->set_keep_alive(true);   // reuse the TCP connection: no port exhaustion under load
    client_->set_tcp_nodelay(true);  // httplib sends headers and body separately: without this, Nagle + delayed ACK stall each call
    spdlog::debug("HttpClient created for {}", addr);
}

HttpClient::HttpClient(const std::string& base_url) {
    // Parse URL: "http://hostname:port" → extract host and port
    // Simple parsing without full URL library
    std::string url = base_url;
    // Remove trailing slash
    if (!url.empty() && url.back() == '/') url.pop_back();

    client_ = std::make_unique<httplib::Client>(url);
    client_->set_connection_timeout(5);
    client_->set_read_timeout(10);
    client_->set_write_timeout(5);
    client_->set_keep_alive(true);   // reuse the TCP connection: no port exhaustion under load
    client_->set_tcp_nodelay(true);  // httplib sends headers and body separately: without this, Nagle + delayed ACK stall each call
    spdlog::debug("HttpClient created for {}", url);
}

HttpResponse HttpClient::post(const std::string& path, const json& body) {
    apply_headers();
    std::string json_body = body.dump();
    spdlog::debug("POST {} | Body: {}", path, json_body.substr(0, 200));

    auto result = client_->Post(path, json_body, "application/json");
    auto response = make_response(result);

    spdlog::debug("POST {} → {} | Body: {}", path, response.status,
                  response.body.substr(0, 200));
    return response;
}

HttpResponse HttpClient::get(const std::string& path) {
    apply_headers();
    spdlog::debug("GET {}", path);

    auto result = client_->Get(path);
    auto response = make_response(result);

    spdlog::debug("GET {} → {}", path, response.status);
    return response;
}

HttpResponse HttpClient::put(const std::string& path, const json& body) {
    apply_headers();
    std::string json_body = body.dump();
    spdlog::debug("PUT {} | Body: {}", path, json_body.substr(0, 200));

    auto result = client_->Put(path, json_body, "application/json");
    return make_response(result);
}

HttpResponse HttpClient::delete_request(const std::string& path) {
    apply_headers();
    spdlog::debug("DELETE {}", path);

    auto result = client_->Delete(path);
    return make_response(result);
}

void HttpClient::set_timeout(int seconds) {
    client_->set_read_timeout(seconds);
    client_->set_write_timeout(seconds);
    client_->set_connection_timeout(seconds);
}

void HttpClient::set_header(const std::string& key, const std::string& value) {
    default_headers_[key] = value;
}

void HttpClient::apply_headers() {
    httplib::Headers headers;
    for (const auto& [key, value] : default_headers_) {
        headers.emplace(key, value);
    }
    client_->set_default_headers(headers);
}

HttpResponse HttpClient::make_response(const httplib::Result& result) {
    HttpResponse response;

    if (!result) {
        // Connection failed or timed out
        response.status = 0;
        response.timed_out = (result.error() == httplib::Error::Read ||
                              result.error() == httplib::Error::Connection);
        response.error_message = "HTTP request failed: " + httplib::to_string(result.error());
        spdlog::warn("HTTP request failed: {}", response.error_message);
        return response;
    }

    response.status = result->status;
    response.body = result->body;
    return response;
}

} // namespace dopp::common
