#include "middleware/RateLimiter.h"

#include <stdexcept>

namespace restaurant::middleware {

RateLimiter::RateLimiter(std::size_t maxRequests, std::chrono::seconds window)
    : maxRequests_(maxRequests), window_(window) {
    if (maxRequests_ == 0 || window_.count() <= 0) {
        throw std::invalid_argument("RateLimiter maxRequests and window must be positive");
    }
}

std::size_t RateLimiter::maxRequests() const noexcept {
    return maxRequests_;
}

bool RateLimiter::allow(const std::string& key,
                        std::chrono::steady_clock::time_point now) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& timestamps = buckets_[key];
    const auto cutoff = now - window_;

    while (!timestamps.empty() && timestamps.front() <= cutoff) {
        timestamps.pop_front();
    }

    if (timestamps.size() >= maxRequests_) {
        return false;
    }

    timestamps.push_back(now);

    // Periodically prune stale empty buckets to bound memory usage.
    if (buckets_.size() > 10000) {
        for (auto it = buckets_.begin(); it != buckets_.end();) {
            if (it->second.empty() || it->second.back() <= cutoff) {
                it = buckets_.erase(it);
            } else {
                ++it;
            }
        }
    }

    return true;
}

}  // namespace restaurant::middleware
