#pragma once

#include <chrono>
#include <optional>
#include <string_view>

namespace restaurant::models {

enum class PublicSessionLifetime { Open, ClosedGrace, Expired };

// Ages come from the same UTC clock and statement for both timestamps.
constexpr PublicSessionLifetime publicSessionLifetime(
    std::string_view status,
    std::chrono::microseconds ageSinceOpen,
    std::optional<std::chrono::microseconds> ageSinceClose) noexcept {
    using namespace std::chrono;

    if (ageSinceOpen < microseconds::zero() || ageSinceOpen >= hours{72}) {
        return PublicSessionLifetime::Expired;
    }
    if (status == "OPEN") {
        return PublicSessionLifetime::Open;
    }
    if (status == "CLOSED" && ageSinceClose && *ageSinceClose >= microseconds::zero() &&
        *ageSinceClose <= ageSinceOpen && *ageSinceClose < hours{24}) {
        return PublicSessionLifetime::ClosedGrace;
    }
    return PublicSessionLifetime::Expired;
}

}  // namespace restaurant::models
