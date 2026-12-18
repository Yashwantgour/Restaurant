#include "services/RestaurantService.h"

#include "validators/AuthValidator.h"
#include "validators/RestaurantValidator.h"

#include <json/json.h>

#include <memory>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace restaurant::services {

namespace {

bool isValidJsonObjectString(const std::string& raw) {
    Json::CharReaderBuilder builder;
    Json::Value val;
    std::string errs;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    return reader->parse(raw.data(), raw.data() + raw.size(), &val, &errs) && val.isObject();
}

RestaurantProfileResult profileError(RestaurantErrorCode code, std::string message) {
    RestaurantProfileResult r;
    r.ok = false;
    r.errorCode = code;
    r.message = std::move(message);
    return r;
}

RestaurantSettingsResult settingsError(RestaurantErrorCode code, std::string message) {
    RestaurantSettingsResult r;
    r.ok = false;
    r.errorCode = code;
    r.message = std::move(message);
    return r;
}

}  // namespace

RestaurantService::RestaurantService(std::shared_ptr<repositories::IRestaurantRepository> repo)
    : repo_(std::move(repo)) {
    if (!repo_) {
        throw std::invalid_argument("RestaurantService requires a non-null repository");
    }
}

RestaurantProfileResult RestaurantService::getProfile(const middleware::TenantContext& ctx) {
    const auto restOpt = repo_->getProfile(ctx);
    if (!restOpt.has_value()) {
        return profileError(RestaurantErrorCode::NotFound, "Restaurant workspace was not found");
    }
    RestaurantProfileResult res;
    res.ok = true;
    res.restaurant = restOpt;
    return res;
}

RestaurantProfileResult RestaurantService::updateProfile(
    const middleware::TenantContext& ctx,
    const models::RestaurantProfilePatch& rawPatch) {
    using validators::AuthValidator;
    using validators::RestaurantValidator;

    models::RestaurantProfilePatch clean;
    std::string err;
    bool hasAnyField = false;

    if (rawPatch.restaurantName.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.restaurantName);
        if (!AuthValidator::isValidRestaurantName(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.restaurantName = val;
        hasAnyField = true;
    }

    if (rawPatch.slug.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.slug);
        if (!AuthValidator::isValidSlug(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.slug = val;
        hasAnyField = true;
    }

    if (rawPatch.restaurantType.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.restaurantType);
        if (!RestaurantValidator::isValidRestaurantType(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.restaurantType = val;
        hasAnyField = true;
    }

    if (rawPatch.address.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.address);
        if (!RestaurantValidator::isValidAddress(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.address = val;
        hasAnyField = true;
    }

    if (rawPatch.phone.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.phone);
        std::optional<std::string> opt = val.empty() ? std::nullopt : std::optional<std::string>(val);
        if (!AuthValidator::isValidPhone(opt, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.phone = val;
        hasAnyField = true;
    }

    if (rawPatch.email.has_value()) {
        const std::string val = AuthValidator::normalizeEmail(*rawPatch.email);
        if (!AuthValidator::isValidEmail(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.email = val;
        hasAnyField = true;
    }

    if (rawPatch.logoUrl.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.logoUrl);
        if (!RestaurantValidator::isValidLogoUrl(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.logoUrl = val;
        hasAnyField = true;
    }

    if (rawPatch.timezone.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.timezone);
        if (!RestaurantValidator::isValidTimezone(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.timezone = val;
        hasAnyField = true;
    }

    if (rawPatch.currency.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.currency);
        if (!AuthValidator::isValidCurrency(val, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.currency = val;
        hasAnyField = true;
    }

    if (rawPatch.taxRatePercent.has_value()) {
        std::string normalizedRate;
        if (!RestaurantValidator::normalizeAndValidateTaxRate(
                *rawPatch.taxRatePercent, normalizedRate, err)) {
            return profileError(RestaurantErrorCode::ValidationError, err);
        }
        clean.taxRatePercent = normalizedRate;
        hasAnyField = true;
    }

    if (rawPatch.businessHoursJson.has_value()) {
        const std::string val = AuthValidator::trim(*rawPatch.businessHoursJson);
        if (!isValidJsonObjectString(val)) {
            return profileError(RestaurantErrorCode::ValidationError,
                                "businessHours must be a valid JSON object");
        }
        clean.businessHoursJson = val;
        hasAnyField = true;
    }

    if (!hasAnyField) {
        return profileError(RestaurantErrorCode::ValidationError,
                            "At least one updatable profile field is required");
    }

    const auto upd = repo_->updateProfile(ctx, clean);
    switch (upd.status) {
        case repositories::UpdateProfileStatus::Updated: {
            RestaurantProfileResult res;
            res.ok = true;
            res.message = "Restaurant profile updated";
            res.restaurant = upd.restaurant;
            return res;
        }
        case repositories::UpdateProfileStatus::DuplicateSlug:
            return profileError(RestaurantErrorCode::DuplicateSlug,
                                "A restaurant with this slug already exists");
        case repositories::UpdateProfileStatus::NotFound:
            return profileError(RestaurantErrorCode::NotFound,
                                "Restaurant workspace was not found");
    }
    return profileError(RestaurantErrorCode::NotFound, "Restaurant workspace was not found");
}

RestaurantSettingsResult RestaurantService::getSettings(const middleware::TenantContext& ctx) {
    RestaurantSettingsResult res;
    res.ok = true;
    res.settings = repo_->getSettings(ctx);
    return res;
}

RestaurantSettingsResult RestaurantService::updateSettings(
    const middleware::TenantContext& ctx,
    const std::vector<std::pair<std::string, std::string>>& rawItems,
    bool replaceAll) {
    using validators::AuthValidator;
    using validators::RestaurantValidator;

    if (!replaceAll && rawItems.empty()) {
        return settingsError(RestaurantErrorCode::ValidationError,
                             "At least one setting key/value pair is required");
    }
    if (rawItems.size() > 100) {
        return settingsError(RestaurantErrorCode::ValidationError,
                             "Too many settings keys in a single request (max 100)");
    }

    std::vector<std::pair<std::string, std::string>> cleanItems;
    cleanItems.reserve(rawItems.size());
    std::unordered_set<std::string> seenKeys;
    std::string err;

    for (const auto& [rawKey, rawVal] : rawItems) {
        const std::string key = AuthValidator::trim(rawKey);
        if (!RestaurantValidator::isValidSettingKey(key, err)) {
            return settingsError(RestaurantErrorCode::ValidationError, err);
        }
        if (!RestaurantValidator::isValidSettingValue(rawVal, err)) {
            return settingsError(RestaurantErrorCode::ValidationError, err);
        }
        if (!seenKeys.insert(key).second) {
            return settingsError(RestaurantErrorCode::ValidationError,
                                 "Duplicate setting key: " + key);
        }
        cleanItems.emplace_back(key, rawVal);
    }

    RestaurantSettingsResult res;
    res.ok = true;
    res.message = "Restaurant settings updated";
    res.settings = repo_->upsertSettings(ctx, cleanItems, replaceAll);
    return res;
}

}  // namespace restaurant::services
