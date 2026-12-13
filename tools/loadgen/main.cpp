// dopp-loadgen: load generator for the saga engine.
//
//   dopp-loadgen --orders 10000 --threads 32 [--rate 200] [--url http://127.0.0.1:8080]
//                [--products id1,id2,...] [--drain-timeout 900]
//
// Submits N orders (each with a unique Idempotency-Key), open-loop at --rate orders/s
// (0 = as fast as the threads can go), records submit latency, then waits until no saga
// is in flight. End-to-end saga latency is computed from Postgres timestamps by
// scripts/load_test.ps1, which is more precise than client-side polling.

#ifdef _WIN32
#include <winsock2.h>
#endif
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;

namespace {

std::string arg(int argc, char** argv, const std::string& name, const std::string& fallback) {
    for (int i = 1; i + 1 < argc; ++i) if (name == argv[i]) return argv[i + 1];
    return fallback;
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    for (std::string part; std::getline(ss, part, sep);) if (!part.empty()) out.push_back(part);
    return out;
}

double pct(std::vector<double>& v, double p) {   // v must be sorted
    if (v.empty()) return 0;
    size_t i = static_cast<size_t>(p * (v.size() - 1) + 0.5);
    return v[std::min(i, v.size() - 1)];
}

int in_flight(httplib::Client& c) {
    auto r = c.Get("/api/v1/dashboard/summary");
    if (!r || r->status != 200) return -1;
    auto j = nlohmann::json::parse(r->body, nullptr, false);
    if (j.is_discarded()) return -1;
    return j.value("STARTED", 0) + j.value("RUNNING", 0) + j.value("COMPENSATING", 0);
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    const std::string url = arg(argc, argv, "--url", "http://127.0.0.1:8080");
    const int orders = std::stoi(arg(argc, argv, "--orders", "1000"));
    const int threads = std::max(1, std::stoi(arg(argc, argv, "--threads", "32")));
    const double rate = std::stod(arg(argc, argv, "--rate", "0"));
    const int drain_timeout = std::stoi(arg(argc, argv, "--drain-timeout", "900"));
    const auto products = split(arg(argc, argv, "--products", "b1000000-0000-0000-0000-000000000001"), ',');
    const std::string run_id = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());

    std::printf("loadgen: %d orders, %d threads, rate %s, %zu products -> %s\n", orders, threads,
                rate > 0 ? (std::to_string(static_cast<int>(rate)) + "/s").c_str() : "max", products.size(), url.c_str());

    std::atomic<int> next{0};
    std::mutex mu;
    std::vector<double> latencies;
    std::map<int, int> codes;
    std::map<std::string, int> errors;
    std::atomic<int> retries{0};
    latencies.reserve(orders);
    const auto start = Clock::now();

    auto worker = [&](int t) {
        httplib::Client client(url);
        client.set_keep_alive(true);
        client.set_tcp_nodelay(true);
        client.set_connection_timeout(5);
        client.set_read_timeout(30);
        std::mt19937 rng(t * 7919 + 1);
        std::vector<double> my_lat;
        std::map<int, int> my_codes;
        for (int i; (i = next++) < orders;) {
            if (rate > 0) std::this_thread::sleep_until(start + std::chrono::microseconds(static_cast<long long>(i * 1e6 / rate)));
            nlohmann::json body = {
                {"customer_id", "c0000000-0000-0000-0000-000000000001"},
                {"amount", 49.99},
                {"items", {{{"product_id", products[rng() % products.size()]}, {"quantity", 1}}}}};
            httplib::Headers h = {{"Idempotency-Key", "load-" + run_id + "-" + std::to_string(i)}};
            auto t0 = Clock::now();
            int status = 0;
            // Like a real client: on a network error or 5xx, retry with the SAME key. The server
            // dedupes, so a retry of a request that actually landed can't create a second order.
            for (int attempt = 0; attempt < 3; ++attempt) {
                if (attempt) { ++retries; std::this_thread::sleep_for(std::chrono::milliseconds(100 << attempt)); }
                auto r = client.Post("/api/v1/orders", h, body.dump(), "application/json");
                status = r ? r->status : 0;
                if (!r) { std::lock_guard<std::mutex> lock(mu); ++errors[httplib::to_string(r.error())]; }
                if (status != 0 && status < 500) break;
            }
            my_lat.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            ++my_codes[status];
        }
        std::lock_guard<std::mutex> lock(mu);
        latencies.insert(latencies.end(), my_lat.begin(), my_lat.end());
        for (auto& [code, n] : my_codes) codes[code] += n;
    };

    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back(worker, t);
    for (auto& th : pool) th.join();
    const double submit_s = std::chrono::duration<double>(Clock::now() - start).count();

    // Wait for the engine to drain everything we submitted.
    httplib::Client poll(url);
    int remaining = -1;
    for (;;) {
        remaining = in_flight(poll);
        if (remaining == 0) break;
        if (std::chrono::duration<double>(Clock::now() - start).count() > drain_timeout) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    const double total_s = std::chrono::duration<double>(Clock::now() - start).count();

    std::sort(latencies.begin(), latencies.end());
    std::string code_str;
    for (auto& [code, n] : codes) code_str += (code_str.empty() ? "" : ", ") + std::to_string(code) + ":" + std::to_string(n);

    std::string err_str;
    for (auto& [name, n] : errors) err_str += (err_str.empty() ? "" : ", ") + name + ":" + std::to_string(n);
    std::printf("submit:  %.1f s, %.0f orders/s, final HTTP {%s}, %d retries (same Idempotency-Key)%s%s\n",
                submit_s, orders / submit_s, code_str.c_str(), retries.load(),
                err_str.empty() ? "" : ", network errors: ", err_str.c_str());
    std::printf("submit latency ms: p50 %.1f  p95 %.1f  p99 %.1f  max %.1f\n",
                pct(latencies, 0.50), pct(latencies, 0.95), pct(latencies, 0.99), latencies.empty() ? 0 : latencies.back());
    std::printf("drained: %s after %.1f s (%d still in flight)\n", remaining == 0 ? "yes" : "NO", total_s, remaining);

    nlohmann::json summary = {{"orders", orders}, {"threads", threads}, {"rate", rate}, {"submit_s", submit_s},
                              {"submit_p50_ms", pct(latencies, 0.50)}, {"submit_p99_ms", pct(latencies, 0.99)},
                              {"total_s", total_s}, {"drained", remaining == 0}};
    std::printf("JSON %s\n", summary.dump().c_str());
    return remaining == 0 ? 0 : 2;
}
