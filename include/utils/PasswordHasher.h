#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace restaurant::utils {

/**
 * Abstract password hashing interface for OOP separation & fast unit testing.
 */
class IPasswordHasher {
public:
    virtual ~IPasswordHasher() = default;
    virtual std::string hash(std::string_view password) const = 0;
    virtual bool verify(std::string_view password, std::string_view encodedHash) const = 0;
};

/**
 * Argon2id password hasher backed by libargon2 and OpenSSL CSPRNG salts.
 */
class Argon2idPasswordHasher final : public IPasswordHasher {
public:
    Argon2idPasswordHasher(std::uint32_t timeCost = 2,
                           std::uint32_t memoryCostKiB = 65536,
                           std::uint32_t parallelism = 1);

    std::string hash(std::string_view password) const override;
    bool verify(std::string_view password, std::string_view encodedHash) const override;

private:
    std::uint32_t timeCost_;
    std::uint32_t memoryCostKiB_;
    std::uint32_t parallelism_;
};

}  // namespace restaurant::utils
