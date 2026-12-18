#pragma once

#include <chrono>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>

namespace restaurant::middleware {

/**
 * Thread-safe sliding-window rate limiter keyed by (bucket, clientKey).
 * Protects authentication and public endpoints against brute-force attacks.
 */
class RateLimiter {
public:
    RateLimiter(std::size_t maxRequests, std::chrono::seconds window);

    /**
     * Record a request for `key` at `now` (defaults to steady_clock::now()).
     * Returns true if allowed, false if rate limit exceeded.
     */
    bool allow(const std::string& key,
               std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    std::size_t maxRequests() const noexcept;

private:
    std::size_t maxRequests_;
    std::chrono::seconds window_;
    std::mutex mutex_;
    std::unordered_map<std::string, std::deque<std::chrono::steady_clock::time_point>> buckets_;
};

}  // namespace restaurant::middleware
