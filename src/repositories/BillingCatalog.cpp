#include "repositories/BillingCatalog.h"
#include "BillingGrantPolicy.h"
#include "utils/Crypto.h"

#include <drogon/drogon.h>

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace restaurant::repositories {
namespace {

using utils::Crypto;
constexpr auto path = "/internal/billing-catalog";
constexpr auto challengeHeader = "X-Billing-Catalog-Challenge";
constexpr auto proofHeader = "X-Billing-Catalog-Proof";

std::string env(const char* name, const char* fallback = "") {
    const char* value = std::getenv(name);
    return value && *value ? value : fallback;
}

bool hexKey(std::string_view value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::string challengeProof(const std::string& key, const std::string& nonce) {
    return Crypto::hmacSha256Hex(key, "billing-catalog/request/" + nonce);
}

std::string responseProof(const std::string& key, const std::string& nonce,
                          const std::string& server, const std::string& schema, const std::string& definer) {
    return Crypto::hmacSha256Hex(key, "billing-catalog/verified/" + nonce + "/" + server + "/" + schema + "/" + definer);
}

std::string serverUuid(const drogon::orm::DbClientPtr& db) {
    return db->execSqlSync("SELECT @@server_uuid")[0][0].as<std::string>();
}

bool catalogMatches(const drogon::orm::DbClientPtr& db, const std::string& definer, const std::string& legacyDefiner) {
    const auto identity = db->execSqlSync("SELECT CURRENT_USER(), CURRENT_ROLE(), @@GLOBAL.mandatory_roles");
    if (identity[0][0].as<std::string>() != definer || identity[0][1].as<std::string>() != "NONE" ||
        !identity[0][2].as<std::string>().empty()) {
        std::cerr << "Billing catalog inspection identity or roles differ\n";
        return false;
    }
    const auto catalog = db->execSqlSync(config::billingCatalogQuery);
    std::istringstream expected(config::billingCatalogExpected);
    for (const auto& object : catalog) {
        std::string row;
        if (!std::getline(expected, row)) {
            std::cerr << "Billing catalog contains unexpected objects\n";
            return false;
        }
        if (!row.empty() && row.back() == '\r') row.pop_back();
        const auto objectKey = object["object_key"].as<std::string>();
        const auto& fingerprint = object["fingerprint"];
        if (fingerprint.isNull() || row != objectKey + "\t" + fingerprint.as<std::string>()) {
            std::cerr << "Billing catalog differs at " << objectKey << '\n';
            return false;
        }
        if (objectKey.starts_with("trigger:") || objectKey.starts_with("routine:") || objectKey.starts_with("view:")) {
            const auto& expectedDefiner = objectKey.starts_with("trigger:billing009_") ? legacyDefiner : definer;
            if (object["object_definer"].as<std::string>() != expectedDefiner) {
                std::cerr << "Billing catalog definer differs at " << objectKey << '\n';
                return false;
            }
        }
    }
    std::string remaining;
    if (catalog.empty() || std::getline(expected, remaining)) {
        std::cerr << "Billing catalog definitions are incomplete\n";
        return false;
    }
    return true;
}

}  // namespace

bool verifyBillingCatalog(const drogon::orm::DbClientPtr& runtime, const drogon::orm::DbClientPtr& billing,
                          const config::AppConfig& cfg) {
    const auto origin = env("BILLING_CATALOG_URL");
    const auto key = env("BILLING_CATALOG_KEY");
    if (!hexKey(key) || !config::isSecurePaymentWebhookSecret(key) ||
        !(origin.starts_with("http://") || origin.starts_with("https://"))) return false;
    const auto server = serverUuid(runtime);
    if (server.empty() || serverUuid(billing) != server) return false;

    const auto nonce = Crypto::generateRandomTokenHex(32);
    const auto client = drogon::HttpClient::newHttpClient(origin);
    const auto request = drogon::HttpRequest::newHttpRequest();
    request->setPath(path);
    request->setMethod(drogon::Post);
    request->addHeader(challengeHeader, nonce);
    request->addHeader(proofHeader, challengeProof(key, nonce));
    const auto [result, response] = client->sendRequest(request, 10.0);
    return result == drogon::ReqResult::Ok && response && response->statusCode() == drogon::k204NoContent &&
        Crypto::constantTimeEquals(response->getHeader(proofHeader),
            responseProof(key, nonce, server, cfg.dbName, cfg.dbMigrationUser + "@%"));
}

int runBillingCatalogVerifier() {
    try {
        const auto key = env("BILLING_CATALOG_KEY");
        const auto user = env("DB_MIGRATION_USER");
        const auto password = env("DB_MIGRATION_PASSWORD");
        const auto schema = env("DB_NAME", "restaurant_saas");
        const auto definer = user + "@%";
        const auto legacyDefiner = env("DB_LEGACY_TRIGGER_DEFINER", definer.c_str());
        if (!hexKey(key) || !config::isSecurePaymentWebhookSecret(key) || user.empty() || password.empty()) {
            throw std::runtime_error("Invalid configuration");
        }

        drogon::orm::MysqlConfig mysql;
        mysql.host = env("DB_HOST", "mysql");
        mysql.port = static_cast<unsigned short>(std::stoul(env("DB_PORT", "3306")));
        mysql.databaseName = schema;
        mysql.username = user;
        mysql.password = password;
        mysql.connectionNumber = 1;
        mysql.name = "billing_catalog";
        mysql.isFast = false;
        mysql.characterSet = "utf8mb4";
        mysql.timeout = 5.0;
        auto& app = drogon::app();
        app.addDbClient(mysql);
        app.addListener("0.0.0.0", 8081);
        app.registerHandler(path, [key, schema, definer, legacyDefiner](
            const drogon::HttpRequestPtr& request, std::function<void(const drogon::HttpResponsePtr&)>&& respond) {
            auto response = drogon::HttpResponse::newHttpResponse();
            response->setStatusCode(drogon::k403Forbidden);
            try {
                const auto nonce = request->getHeader(challengeHeader);
                if (hexKey(nonce) && Crypto::constantTimeEquals(request->getHeader(proofHeader), challengeProof(key, nonce))) {
                    response->setStatusCode(drogon::k503ServiceUnavailable);
                    const auto db = drogon::app().getDbClient("billing_catalog");
                    if (!db) {
                        std::cerr << "Billing catalog database client is unavailable\n";
                    } else if (catalogMatches(db, definer, legacyDefiner)) {
                        response->addHeader(proofHeader, responseProof(key, nonce, serverUuid(db), schema, definer));
                        response->setStatusCode(drogon::k204NoContent);
                    }
                }
            } catch (const std::exception&) {
                std::cerr << "Billing catalog metadata inspection failed\n";
            }
            respond(response);
        }, {drogon::Post});
        app.run();
        return 0;
    } catch (const std::exception&) {
        std::cerr << "Billing catalog verifier startup failed\n";
        return 1;
    }
}

}
