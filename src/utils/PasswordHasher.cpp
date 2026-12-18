#include "utils/PasswordHasher.h"

#include <argon2.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>

#include <array>
#include <stdexcept>
#include <string>

namespace restaurant::utils {

namespace {
constexpr std::size_t kSaltLength = 16;
constexpr std::size_t kHashLength = 32;
constexpr std::size_t kEncodedMaxLength = 256;
}  // namespace

Argon2idPasswordHasher::Argon2idPasswordHasher(std::uint32_t timeCost,
                                               std::uint32_t memoryCostKiB,
                                               std::uint32_t parallelism)
    : timeCost_(timeCost), memoryCostKiB_(memoryCostKiB), parallelism_(parallelism) {
    if (timeCost_ == 0 || memoryCostKiB_ < 8 || parallelism_ == 0) {
        throw std::invalid_argument("Invalid Argon2id cost parameters");
    }
}

std::string Argon2idPasswordHasher::hash(std::string_view password) const {
    if (password.empty()) {
        throw std::invalid_argument("Password must not be empty");
    }

    std::array<unsigned char, kSaltLength> salt{};
    if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1) {
        throw std::runtime_error("CSPRNG salt generation failed");
    }

    std::array<char, kEncodedMaxLength> encoded{};
    const int rc = argon2id_hash_encoded(
        timeCost_,
        memoryCostKiB_,
        parallelism_,
        password.data(),
        password.size(),
        salt.data(),
        salt.size(),
        kHashLength,
        encoded.data(),
        encoded.size());

    OPENSSL_cleanse(salt.data(), salt.size());

    if (rc != ARGON2_OK) {
        throw std::runtime_error(std::string("Argon2id hashing failed: ") +
                                 argon2_error_message(rc));
    }

    return std::string(encoded.data());
}

bool Argon2idPasswordHasher::verify(std::string_view password,
                                    std::string_view encodedHash) const {
    if (password.empty() || encodedHash.empty()) {
        return false;
    }
    const std::string encodedCopy(encodedHash);
    const int rc = argon2id_verify(encodedCopy.c_str(), password.data(), password.size());
    return rc == ARGON2_OK;
}

}  // namespace restaurant::utils
