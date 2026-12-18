#include "utils/Crypto.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <array>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace restaurant::utils {

namespace {

std::string toLowerHex(const unsigned char* data, std::size_t len) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (std::size_t i = 0; i < len; ++i) {
        oss << std::setw(2) << static_cast<unsigned int>(data[i]);
    }
    return oss.str();
}

}  // namespace

std::string Crypto::generateRandomTokenHex(std::size_t numBytes) {
    if (numBytes == 0) {
        throw std::invalid_argument("numBytes must be greater than 0");
    }
    std::vector<unsigned char> buffer(numBytes);
    if (RAND_bytes(buffer.data(), static_cast<int>(buffer.size())) != 1) {
        throw std::runtime_error("CSPRNG RAND_bytes failed");
    }
    const std::string hex = toLowerHex(buffer.data(), buffer.size());
    OPENSSL_cleanse(buffer.data(), buffer.size());
    return hex;
}

std::string Crypto::sha256Hex(std::string_view input) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx) {
        throw std::runtime_error("EVP_MD_CTX_new failed");
    }

    if (EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(ctx.get(), input.data(), input.size()) != 1) {
        throw std::runtime_error("EVP_Digest SHA-256 failed");
    }

    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digestLen = 0;
    if (EVP_DigestFinal_ex(ctx.get(), digest.data(), &digestLen) != 1) {
        throw std::runtime_error("EVP_DigestFinal_ex failed");
    }
    return toLowerHex(digest.data(), digestLen);
}

std::string Crypto::hmacSha256Hex(std::string_view key, std::string_view data) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digestLen = 0;
    const unsigned char* res = HMAC(
        EVP_sha256(),
        key.empty() ? "" : key.data(),
        static_cast<int>(key.size()),
        reinterpret_cast<const unsigned char*>(data.empty() ? "" : data.data()),
        data.size(),
        digest.data(),
        &digestLen);
    if (res == nullptr || digestLen == 0) {
        throw std::runtime_error("HMAC-SHA256 computation failed");
    }
    return toLowerHex(digest.data(), digestLen);
}

bool Crypto::constantTimeEquals(std::string_view lhs, std::string_view rhs) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    if (lhs.empty()) {
        return true;
    }
    return CRYPTO_memcmp(lhs.data(), rhs.data(), lhs.size()) == 0;
}

std::string Crypto::base64UrlEncode(std::string_view input) {
    if (input.empty()) {
        return "";
    }
    const int maxLen = 4 * ((static_cast<int>(input.size()) + 2) / 3);
    std::string b64(static_cast<std::size_t>(maxLen), '\0');
    const int actualLen = EVP_EncodeBlock(
        reinterpret_cast<unsigned char*>(b64.data()),
        reinterpret_cast<const unsigned char*>(input.data()),
        static_cast<int>(input.size()));
    if (actualLen < 0) {
        throw std::runtime_error("EVP_EncodeBlock failed");
    }
    b64.resize(static_cast<std::size_t>(actualLen));

    for (char& ch : b64) {
        if (ch == '+') {
            ch = '-';
        } else if (ch == '/') {
            ch = '_';
        }
    }
    while (!b64.empty() && b64.back() == '=') {
        b64.pop_back();
    }
    return b64;
}

bool Crypto::base64UrlDecode(std::string_view encoded, std::string& output) {
    if (encoded.empty()) {
        output.clear();
        return true;
    }

    std::string b64(encoded);
    for (char& ch : b64) {
        const auto uch = static_cast<unsigned char>(ch);
        if (ch == '-') {
            ch = '+';
        } else if (ch == '_') {
            ch = '/';
        } else if (!((uch >= 'A' && uch <= 'Z') || (uch >= 'a' && uch <= 'z') ||
                     (uch >= '0' && uch <= '9'))) {
            return false;
        }
    }

    const std::size_t mod = b64.size() % 4;
    if (mod == 1) {
        return false;
    }
    if (mod == 2) {
        b64.append("==");
    } else if (mod == 3) {
        b64.push_back('=');
    }

    std::vector<unsigned char> decoded((b64.size() / 4) * 3);
    const int len = EVP_DecodeBlock(
        decoded.data(),
        reinterpret_cast<const unsigned char*>(b64.data()),
        static_cast<int>(b64.size()));
    if (len < 0) {
        return false;
    }

    std::size_t actualLen = static_cast<std::size_t>(len);
    if (b64.size() >= 2 && b64[b64.size() - 1] == '=' && b64[b64.size() - 2] == '=') {
        if (actualLen >= 2) {
            actualLen -= 2;
        }
    } else if (!b64.empty() && b64.back() == '=') {
        if (actualLen >= 1) {
            actualLen -= 1;
        }
    }

    output.assign(reinterpret_cast<const char*>(decoded.data()), actualLen);
    return true;
}

}  // namespace restaurant::utils
