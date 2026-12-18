#include "services/InventoryService.h"

#include "middleware/Rbac.h"
#include "validators/AuthValidator.h"

#include <cctype>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

namespace restaurant::services {
namespace {

std::string toUpperAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return s;
}

bool hasControlChars(std::string_view text, bool allowNewlines = false) noexcept {
    for (unsigned char ch : text) {
        if (ch == 0x7FU) {
            return true;
        }
        if (ch < 0x20U) {
            if (allowNewlines && (ch == '\n' || ch == '\r' || ch == '\t')) {
                continue;
            }
            return true;
        }
    }
    return false;
}

bool isValidDeductionStage(const std::string& stage) noexcept {
    return stage == "PLACED" || stage == "ACCEPTED" || stage == "PREPARING" ||
           stage == "READY" || stage == "SERVED" || stage == "COMPLETED" ||
           stage == "DISABLED";
}

bool isValidTxType(const std::string& t) noexcept {
    return t == "PURCHASE" || t == "WASTAGE" || t == "ADJUSTMENT";
}

bool isValidTxFilterType(const std::string& t) noexcept {
    return isValidTxType(t) || t == "ORDER_DEDUCTION";
}

bool isValidPoCreateStatus(const std::string& s) noexcept {
    return s == "DRAFT" || s == "ORDERED";
}

bool isValidPoFilterStatus(const std::string& s) noexcept {
    return s == "DRAFT" || s == "ORDERED" || s == "RECEIVED" || s == "CANCELLED";
}

bool parseDecimalScaled(std::string_view raw,
                        int maxScale,
                        bool allowNegative,
                        bool allowZero,
                        std::int64_t& scaledOut,
                        std::string& errOut) {
    errOut.clear();
    const std::string trimmed = validators::AuthValidator::trim(raw);
    if (trimmed.empty()) {
        errOut = "Numeric value is required";
        return false;
    }

    std::size_t idx = 0;
    bool neg = false;
    if (trimmed[0] == '-') {
        if (!allowNegative) {
            errOut = "Negative values are not allowed";
            return false;
        }
        neg = true;
        idx = 1;
    } else if (trimmed[0] == '+') {
        idx = 1;
    }

    if (idx >= trimmed.size()) {
        errOut = "Malformed decimal value";
        return false;
    }

    std::size_t dotPos = std::string::npos;
    for (std::size_t i = idx; i < trimmed.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(trimmed[i]);
        if (ch == '.') {
            if (dotPos != std::string::npos) {
                errOut = "Malformed decimal value";
                return false;
            }
            dotPos = i;
        } else if (ch < '0' || ch > '9') {
            errOut = "Value must contain digits and optional decimal point";
            return false;
        }
    }

    const std::string intPart =
        (dotPos == std::string::npos) ? trimmed.substr(idx) : trimmed.substr(idx, dotPos - idx);
    const std::string fracPart =
        (dotPos == std::string::npos) ? "" : trimmed.substr(dotPos + 1);
    if (intPart.empty() || intPart.size() > 9 || fracPart.size() > static_cast<std::size_t>(maxScale)) {
        errOut = "Decimal value exceeds precision or range limits";
        return false;
    }
    if (dotPos != std::string::npos && fracPart.empty()) {
        errOut = "Trailing decimal point without digits";
        return false;
    }

    std::int64_t scaleFactor = 1;
    for (int i = 0; i < maxScale; ++i) {
        scaleFactor *= 10;
    }

    const std::int64_t whole = std::stoll(intPart);
    std::int64_t frac = 0;
    if (!fracPart.empty()) {
        frac = std::stoll(fracPart);
        for (std::size_t i = fracPart.size(); i < static_cast<std::size_t>(maxScale); ++i) {
            frac *= 10;
        }
    }

    std::int64_t combined = whole * scaleFactor + frac;
    if (neg) {
        combined = -combined;
    }
    if (!allowZero && combined == 0) {
        errOut = "Value must be non-zero";
        return false;
    }
    scaledOut = combined;
    return true;
}

}  // namespace

InventoryService::InventoryService(std::shared_ptr<repositories::IInventoryRepository> repo)
    : repo_(std::move(repo)) {
    if (!repo_) {
        throw std::invalid_argument("InventoryService requires a non-null IInventoryRepository");
    }
}

InventoryServiceResult<models::InventoryOverviewRecord> InventoryService::getOverview(
    const middleware::TenantContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryRead))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.read",
                std::nullopt};
    }

    models::InventoryOverviewRecord overview;
    overview.deductionStage = repo_->getDeductionStage(ctx.restaurantId);
    overview.ingredients = repo_->listIngredients(ctx.restaurantId, false, false);
    overview.lowStockIngredients = repo_->listIngredients(ctx.restaurantId, true, true);
    overview.suppliers = repo_->listSuppliers(ctx.restaurantId);
    overview.purchaseOrders = repo_->listPurchaseOrders(ctx.restaurantId, std::nullopt);
    overview.recentTransactions = repo_->listTransactions(ctx.restaurantId, std::nullopt, std::nullopt);
    return {true, InventoryErrorCode::None, "", std::move(overview)};
}

InventoryServiceResult<std::string> InventoryService::setDeductionStage(
    const middleware::TenantContext& ctx,
    const std::string& rawStage) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }

    const std::string stage = toUpperAscii(validators::AuthValidator::trim(rawStage));
    if (!isValidDeductionStage(stage)) {
        return {false, InventoryErrorCode::ValidationError,
                "deductionStage must be one of PLACED, ACCEPTED, PREPARING, READY, SERVED, COMPLETED, DISABLED",
                std::nullopt};
    }

    repo_->setDeductionStage(ctx.restaurantId, ctx.userId, stage);
    return {true, InventoryErrorCode::None, "", stage};
}

InventoryServiceResult<std::vector<models::IngredientRecord>> InventoryService::listIngredients(
    const middleware::TenantContext& ctx,
    bool lowStockOnly,
    bool activeOnly) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryRead))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.read",
                std::nullopt};
    }
    return {true, InventoryErrorCode::None, "",
            repo_->listIngredients(ctx.restaurantId, lowStockOnly, activeOnly)};
}

InventoryServiceResult<models::IngredientRecord> InventoryService::createIngredient(
    const middleware::TenantContext& ctx,
    const CreateIngredientRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }

    repositories::CreateIngredientInput input;
    input.name = validators::AuthValidator::trim(req.name);
    if (input.name.size() < 2 || input.name.size() > 150 || hasControlChars(input.name)) {
        return {false, InventoryErrorCode::ValidationError,
                "Ingredient name must be 2 to 150 characters without control bytes",
                std::nullopt};
    }

    input.unit = validators::AuthValidator::trim(req.unit);
    if (input.unit.empty() || input.unit.size() > 32 || hasControlChars(input.unit)) {
        return {false, InventoryErrorCode::ValidationError,
                "Ingredient unit must be 1 to 32 characters without control bytes",
                std::nullopt};
    }

    if (req.category.has_value()) {
        const std::string cat = validators::AuthValidator::trim(*req.category);
        if (cat.size() > 80 || hasControlChars(cat)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Category must be <= 80 characters without control bytes", std::nullopt};
        }
        if (!cat.empty()) {
            input.category = cat;
        }
    }

    std::string err;
    if (req.currentQuantity.has_value()) {
        if (!parseDecimalScaled(*req.currentQuantity, 3, false, true, input.initialQuantityMilli,
                                err)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Invalid currentQuantity: " + err, std::nullopt};
        }
    }
    if (req.lowStockThreshold.has_value()) {
        if (!parseDecimalScaled(*req.lowStockThreshold, 3, false, true,
                                input.lowStockThresholdMilli, err)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Invalid lowStockThreshold: " + err, std::nullopt};
        }
    }
    input.isActive = req.isActive.value_or(true);

    const auto res = repo_->createIngredient(ctx.restaurantId, ctx.userId, input);
    if (res.status == repositories::InventoryRepoStatus::DuplicateName) {
        return {false, InventoryErrorCode::Conflict,
                "An ingredient with that name already exists in this restaurant", std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.ingredient};
}

InventoryServiceResult<models::IngredientRecord> InventoryService::updateIngredient(
    const middleware::TenantContext& ctx,
    std::uint64_t ingredientId,
    const UpdateIngredientRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (ingredientId == 0) {
        return {false, InventoryErrorCode::ValidationError, "ingredientId must be positive",
                std::nullopt};
    }

    repositories::UpdateIngredientInput input;
    if (req.name.has_value()) {
        const std::string n = validators::AuthValidator::trim(*req.name);
        if (n.size() < 2 || n.size() > 150 || hasControlChars(n)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Ingredient name must be 2 to 150 characters without control bytes",
                    std::nullopt};
        }
        input.name = n;
    }
    if (req.clearCategory) {
        input.clearCategory = true;
    } else if (req.category.has_value()) {
        const std::string cat = validators::AuthValidator::trim(*req.category);
        if (cat.size() > 80 || hasControlChars(cat)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Category must be <= 80 characters without control bytes", std::nullopt};
        }
        if (cat.empty()) {
            input.clearCategory = true;
        } else {
            input.category = cat;
        }
    }
    if (req.unit.has_value()) {
        const std::string u = validators::AuthValidator::trim(*req.unit);
        if (u.empty() || u.size() > 32 || hasControlChars(u)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Ingredient unit must be 1 to 32 characters", std::nullopt};
        }
        input.unit = u;
    }
    if (req.lowStockThreshold.has_value()) {
        std::int64_t threshMilli = 0;
        std::string err;
        if (!parseDecimalScaled(*req.lowStockThreshold, 3, false, true, threshMilli, err)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Invalid lowStockThreshold: " + err, std::nullopt};
        }
        input.lowStockThresholdMilli = threshMilli;
    }
    input.isActive = req.isActive;

    const auto res = repo_->updateIngredient(ctx.restaurantId, ctx.userId, ingredientId, input);
    if (res.status == repositories::InventoryRepoStatus::NotFound) {
        return {false, InventoryErrorCode::NotFound, "Ingredient not found", std::nullopt};
    }
    if (res.status == repositories::InventoryRepoStatus::DuplicateName) {
        return {false, InventoryErrorCode::Conflict,
                "An ingredient with that name already exists in this restaurant", std::nullopt};
    }
    if (res.status == repositories::InventoryRepoStatus::InvalidState) {
        return {false, InventoryErrorCode::Conflict,
                res.detailMessage.empty() ? "Unable to update ingredient unit"
                                          : res.detailMessage,
                std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.ingredient};
}

InventoryServiceResult<std::vector<models::InventoryTransactionRecord>> InventoryService::listTransactions(
    const middleware::TenantContext& ctx,
    std::optional<std::uint64_t> ingredientId,
    const std::optional<std::string>& rawType) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryRead))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.read",
                std::nullopt};
    }

    std::optional<std::string> cleanType;
    if (rawType.has_value()) {
        const std::string t = toUpperAscii(validators::AuthValidator::trim(*rawType));
        if (!t.empty()) {
            if (!isValidTxFilterType(t)) {
                return {false, InventoryErrorCode::ValidationError,
                        "transactionType must be PURCHASE, ORDER_DEDUCTION, WASTAGE, or ADJUSTMENT",
                        std::nullopt};
            }
            cleanType = t;
        }
    }

    return {true, InventoryErrorCode::None, "",
            repo_->listTransactions(ctx.restaurantId, ingredientId, cleanType)};
}

InventoryServiceResult<StockAdjustmentPayload> InventoryService::adjustStock(
    const middleware::TenantContext& ctx,
    const StockTransactionRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (req.ingredientId == 0) {
        return {false, InventoryErrorCode::ValidationError, "ingredientId must be positive",
                std::nullopt};
    }

    const std::string txType =
        toUpperAscii(validators::AuthValidator::trim(req.transactionType));
    if (!isValidTxType(txType)) {
        return {false, InventoryErrorCode::ValidationError,
                "transactionType must be PURCHASE, WASTAGE, or ADJUSTMENT", std::nullopt};
    }

    std::int64_t deltaMilli = 0;
    std::string err;
    if (req.quantityDelta.has_value() && !validators::AuthValidator::trim(*req.quantityDelta).empty()) {
        if (!parseDecimalScaled(*req.quantityDelta, 3, true, false, deltaMilli, err)) {
            return {false, InventoryErrorCode::ValidationError, "Invalid quantityDelta: " + err,
                    std::nullopt};
        }
        if (txType == "PURCHASE" && deltaMilli <= 0) {
            return {false, InventoryErrorCode::ValidationError,
                    "PURCHASE transactions must use a positive quantityDelta", std::nullopt};
        }
        if (txType == "WASTAGE" && deltaMilli >= 0) {
            return {false, InventoryErrorCode::ValidationError,
                    "WASTAGE transactions must use negative quantityDelta or positive quantity",
                    std::nullopt};
        }
    } else if (req.quantity.has_value() && !validators::AuthValidator::trim(*req.quantity).empty()) {
        if (txType == "ADJUSTMENT") {
            return {false, InventoryErrorCode::ValidationError,
                    "ADJUSTMENT requires signed quantityDelta", std::nullopt};
        }
        std::int64_t magMilli = 0;
        if (!parseDecimalScaled(*req.quantity, 3, false, false, magMilli, err)) {
            return {false, InventoryErrorCode::ValidationError, "Invalid quantity: " + err,
                    std::nullopt};
        }
        deltaMilli = (txType == "WASTAGE") ? -magMilli : magMilli;
    } else {
        return {false, InventoryErrorCode::ValidationError,
                "quantityDelta (or quantity) is required", std::nullopt};
    }

    repositories::AdjustStockInput input;
    input.ingredientId = req.ingredientId;
    input.transactionType = txType;
    input.quantityDeltaMilli = deltaMilli;
    if (req.referenceType.has_value()) {
        const std::string rt = toUpperAscii(validators::AuthValidator::trim(*req.referenceType));
        if (rt.size() > 50 || hasControlChars(rt)) {
            return {false, InventoryErrorCode::ValidationError,
                    "referenceType must be <= 50 characters", std::nullopt};
        }
        if (rt == "ORDER" || rt == "ORDER_CANCEL" || rt == "PURCHASE_ORDER" ||
            rt == "OPENING_STOCK") {
            return {false, InventoryErrorCode::ValidationError,
                    "referenceType '" + rt + "' is reserved for system lifecycle transactions",
                    std::nullopt};
        }
        if (!rt.empty()) {
            input.referenceType = rt;
        }
    }
    input.referenceId = req.referenceId;
    if (req.notes.has_value()) {
        const std::string n = validators::AuthValidator::trim(*req.notes);
        if (n.size() > 255 || hasControlChars(n, true)) {
            return {false, InventoryErrorCode::ValidationError,
                    "notes must be <= 255 characters without control bytes", std::nullopt};
        }
        if (!n.empty()) {
            input.notes = n;
        }
    }

    const auto res = repo_->adjustStock(ctx.restaurantId, ctx.userId, input);
    switch (res.status) {
        case repositories::InventoryRepoStatus::Ok:
            return {true, InventoryErrorCode::None, "",
                    StockAdjustmentPayload{*res.ingredient, *res.transaction}};
        case repositories::InventoryRepoStatus::IngredientNotFound:
        case repositories::InventoryRepoStatus::NotFound:
            return {false, InventoryErrorCode::NotFound, "Ingredient not found", std::nullopt};
        case repositories::InventoryRepoStatus::IngredientInactive:
            return {false, InventoryErrorCode::Conflict, "Ingredient is inactive", std::nullopt};
        case repositories::InventoryRepoStatus::InsufficientStock:
            return {false, InventoryErrorCode::InsufficientStock,
                    res.detailMessage.empty() ? "Insufficient ingredient stock" : res.detailMessage,
                    std::nullopt};
        default:
            return {false, InventoryErrorCode::Conflict, "Unable to adjust stock", std::nullopt};
    }
}

InventoryServiceResult<std::vector<models::RecipeIngredientRecord>> InventoryService::getRecipe(
    const middleware::TenantContext& ctx,
    std::uint64_t menuItemId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryRead))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.read",
                std::nullopt};
    }
    if (menuItemId == 0) {
        return {false, InventoryErrorCode::ValidationError, "menuItemId must be positive",
                std::nullopt};
    }
    const auto res = repo_->getRecipeForMenuItem(ctx.restaurantId, menuItemId);
    if (res.status == repositories::InventoryRepoStatus::MenuItemNotFound) {
        return {false, InventoryErrorCode::NotFound, "Menu item not found", std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.items};
}

InventoryServiceResult<std::vector<models::RecipeIngredientRecord>> InventoryService::upsertRecipe(
    const middleware::TenantContext& ctx,
    std::uint64_t menuItemId,
    const std::vector<RecipeEntryRequest>& entries,
    bool replaceAll) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (menuItemId == 0) {
        return {false, InventoryErrorCode::ValidationError, "menuItemId must be positive",
                std::nullopt};
    }
    if (!replaceAll && entries.empty()) {
        return {false, InventoryErrorCode::ValidationError,
                "At least one recipe ingredient is required", std::nullopt};
    }
    if (entries.size() > 100) {
        return {false, InventoryErrorCode::ValidationError,
                "At most 100 recipe ingredients allowed per menu item", std::nullopt};
    }

    std::unordered_set<std::uint64_t> seenIngredients;
    std::vector<repositories::RecipeEntryInput> cleanEntries;
    cleanEntries.reserve(entries.size());
    for (const auto& entry : entries) {
        if (entry.ingredientId == 0) {
            return {false, InventoryErrorCode::ValidationError, "ingredientId must be positive",
                    std::nullopt};
        }
        if (!seenIngredients.insert(entry.ingredientId).second) {
            return {false, InventoryErrorCode::ValidationError,
                    "Duplicate ingredientId in recipe payload", std::nullopt};
        }
        std::int64_t qtyMilli = 0;
        std::string err;
        if (!parseDecimalScaled(entry.quantityRequired, 3, false, false, qtyMilli, err)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Invalid quantityRequired: " + err, std::nullopt};
        }
        cleanEntries.push_back({entry.ingredientId, qtyMilli});
    }

    const auto res = repo_->upsertRecipe(ctx.restaurantId, ctx.userId, menuItemId, cleanEntries,
                                         replaceAll);
    if (res.status == repositories::InventoryRepoStatus::MenuItemNotFound) {
        return {false, InventoryErrorCode::NotFound, "Menu item not found", std::nullopt};
    }
    if (res.status == repositories::InventoryRepoStatus::IngredientNotFound) {
        return {false, InventoryErrorCode::NotFound, "Ingredient not found for this restaurant",
                std::nullopt};
    }
    if (res.status == repositories::InventoryRepoStatus::InvalidState) {
        return {false, InventoryErrorCode::ValidationError,
                res.detailMessage.empty() ? "Recipe exceeds limit" : res.detailMessage,
                std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.items};
}

InventoryServiceResult<bool> InventoryService::deleteRecipeIngredient(
    const middleware::TenantContext& ctx,
    std::uint64_t menuItemId,
    std::uint64_t ingredientId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (menuItemId == 0 || ingredientId == 0) {
        return {false, InventoryErrorCode::ValidationError,
                "menuItemId and ingredientId must be positive", std::nullopt};
    }

    const auto st = repo_->deleteRecipeIngredient(ctx.restaurantId, ctx.userId, menuItemId,
                                                  ingredientId);
    if (st == repositories::InventoryRepoStatus::NotFound) {
        return {false, InventoryErrorCode::NotFound, "Recipe mapping not found", std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", true};
}

InventoryServiceResult<std::vector<models::SupplierRecord>> InventoryService::listSuppliers(
    const middleware::TenantContext& ctx) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryRead))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.read",
                std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", repo_->listSuppliers(ctx.restaurantId)};
}

InventoryServiceResult<models::SupplierRecord> InventoryService::createSupplier(
    const middleware::TenantContext& ctx,
    const CreateSupplierRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }

    repositories::CreateSupplierInput input;
    input.name = validators::AuthValidator::trim(req.name);
    if (input.name.size() < 2 || input.name.size() > 150 || hasControlChars(input.name)) {
        return {false, InventoryErrorCode::ValidationError,
                "Supplier name must be 2 to 150 characters", std::nullopt};
    }

    std::string err;
    if (req.phone.has_value()) {
        const std::string ph = validators::AuthValidator::trim(*req.phone);
        if (!ph.empty()) {
            if (!validators::AuthValidator::isValidPhone(ph, err)) {
                return {false, InventoryErrorCode::ValidationError, err, std::nullopt};
            }
            input.phone = ph;
        }
    }
    if (req.email.has_value()) {
        const std::string em = validators::AuthValidator::normalizeEmail(*req.email);
        if (!em.empty()) {
            if (!validators::AuthValidator::isValidEmail(em, err)) {
                return {false, InventoryErrorCode::ValidationError, err, std::nullopt};
            }
            input.email = em;
        }
    }
    if (req.address.has_value()) {
        const std::string addr = validators::AuthValidator::trim(*req.address);
        if (addr.size() > 400 || hasControlChars(addr, true)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Address must be <= 400 characters", std::nullopt};
        }
        if (!addr.empty()) {
            input.address = addr;
        }
    }

    const auto res = repo_->createSupplier(ctx.restaurantId, ctx.userId, input);
    return {true, InventoryErrorCode::None, "", res.supplier};
}

InventoryServiceResult<models::SupplierRecord> InventoryService::updateSupplier(
    const middleware::TenantContext& ctx,
    std::uint64_t supplierId,
    const UpdateSupplierRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (supplierId == 0) {
        return {false, InventoryErrorCode::ValidationError, "supplierId must be positive",
                std::nullopt};
    }

    repositories::UpdateSupplierInput input;
    if (req.name.has_value()) {
        const std::string n = validators::AuthValidator::trim(*req.name);
        if (n.size() < 2 || n.size() > 150 || hasControlChars(n)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Supplier name must be 2 to 150 characters", std::nullopt};
        }
        input.name = n;
    }

    std::string err;
    if (req.clearPhone) {
        input.clearPhone = true;
    } else if (req.phone.has_value()) {
        const std::string ph = validators::AuthValidator::trim(*req.phone);
        if (ph.empty()) {
            input.clearPhone = true;
        } else {
            if (!validators::AuthValidator::isValidPhone(ph, err)) {
                return {false, InventoryErrorCode::ValidationError, err, std::nullopt};
            }
            input.phone = ph;
        }
    }
    if (req.clearEmail) {
        input.clearEmail = true;
    } else if (req.email.has_value()) {
        const std::string em = validators::AuthValidator::normalizeEmail(*req.email);
        if (em.empty()) {
            input.clearEmail = true;
        } else {
            if (!validators::AuthValidator::isValidEmail(em, err)) {
                return {false, InventoryErrorCode::ValidationError, err, std::nullopt};
            }
            input.email = em;
        }
    }
    if (req.clearAddress) {
        input.clearAddress = true;
    } else if (req.address.has_value()) {
        const std::string addr = validators::AuthValidator::trim(*req.address);
        if (addr.size() > 400 || hasControlChars(addr, true)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Address must be <= 400 characters", std::nullopt};
        }
        if (addr.empty()) {
            input.clearAddress = true;
        } else {
            input.address = addr;
        }
    }

    const auto res = repo_->updateSupplier(ctx.restaurantId, ctx.userId, supplierId, input);
    if (res.status == repositories::InventoryRepoStatus::NotFound) {
        return {false, InventoryErrorCode::NotFound, "Supplier not found", std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.supplier};
}

InventoryServiceResult<std::vector<models::PurchaseOrderRecord>> InventoryService::listPurchaseOrders(
    const middleware::TenantContext& ctx,
    const std::optional<std::string>& rawStatus) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryRead))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.read",
                std::nullopt};
    }

    std::optional<std::string> cleanStatus;
    if (rawStatus.has_value()) {
        const std::string s = toUpperAscii(validators::AuthValidator::trim(*rawStatus));
        if (!s.empty()) {
            if (!isValidPoFilterStatus(s)) {
                return {false, InventoryErrorCode::ValidationError,
                        "status filter must be DRAFT, ORDERED, RECEIVED, or CANCELLED",
                        std::nullopt};
            }
            cleanStatus = s;
        }
    }

    return {true, InventoryErrorCode::None, "",
            repo_->listPurchaseOrders(ctx.restaurantId, cleanStatus)};
}

InventoryServiceResult<models::PurchaseOrderRecord> InventoryService::createPurchaseOrder(
    const middleware::TenantContext& ctx,
    const CreatePurchaseOrderRequest& req) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (req.supplierId == 0) {
        return {false, InventoryErrorCode::ValidationError, "supplierId must be positive",
                std::nullopt};
    }
    if (req.items.empty() || req.items.size() > 100) {
        return {false, InventoryErrorCode::ValidationError,
                "Purchase order must have 1 to 100 items", std::nullopt};
    }

    repositories::CreatePurchaseOrderInput input;
    input.supplierId = req.supplierId;
    if (req.status.has_value() && !validators::AuthValidator::trim(*req.status).empty()) {
        input.status = toUpperAscii(validators::AuthValidator::trim(*req.status));
        if (!isValidPoCreateStatus(input.status)) {
            return {false, InventoryErrorCode::ValidationError,
                    "Purchase order initial status must be DRAFT or ORDERED", std::nullopt};
        }
    }

    for (const auto& it : req.items) {
        if (it.ingredientId == 0) {
            return {false, InventoryErrorCode::ValidationError, "ingredientId must be positive",
                    std::nullopt};
        }
        std::int64_t qtyMilli = 0;
        std::int64_t costCents = 0;
        std::string err;
        if (!parseDecimalScaled(it.quantity, 3, false, false, qtyMilli, err)) {
            return {false, InventoryErrorCode::ValidationError, "Invalid quantity: " + err,
                    std::nullopt};
        }
        if (!parseDecimalScaled(it.unitCost, 2, false, true, costCents, err)) {
            return {false, InventoryErrorCode::ValidationError, "Invalid unitCost: " + err,
                    std::nullopt};
        }
        input.items.push_back({it.ingredientId, qtyMilli, costCents});
    }

    const auto res = repo_->createPurchaseOrder(ctx.restaurantId, ctx.userId, input);
    if (res.status == repositories::InventoryRepoStatus::SupplierNotFound) {
        return {false, InventoryErrorCode::NotFound, "Supplier not found", std::nullopt};
    }
    if (res.status == repositories::InventoryRepoStatus::IngredientNotFound) {
        return {false, InventoryErrorCode::NotFound, "Ingredient not found", std::nullopt};
    }
    if (res.status == repositories::InventoryRepoStatus::InvalidState) {
        return {false, InventoryErrorCode::ValidationError,
                res.detailMessage.empty() ? "Invalid purchase order calculation"
                                          : res.detailMessage,
                std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.purchaseOrder};
}

InventoryServiceResult<models::PurchaseOrderRecord> InventoryService::receivePurchaseOrder(
    const middleware::TenantContext& ctx,
    std::uint64_t purchaseOrderId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (purchaseOrderId == 0) {
        return {false, InventoryErrorCode::ValidationError, "purchaseOrderId must be positive",
                std::nullopt};
    }

    const auto res =
        repo_->receivePurchaseOrder(ctx.restaurantId, ctx.userId, purchaseOrderId);
    if (res.status == repositories::InventoryRepoStatus::NotFound) {
        return {false, InventoryErrorCode::NotFound, "Purchase order not found", std::nullopt};
    }
    if (res.status != repositories::InventoryRepoStatus::Ok) {
        return {false, InventoryErrorCode::Conflict,
                res.detailMessage.empty() ? "Cannot receive purchase order" : res.detailMessage,
                std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.purchaseOrder};
}

InventoryServiceResult<models::PurchaseOrderRecord> InventoryService::cancelPurchaseOrder(
    const middleware::TenantContext& ctx,
    std::uint64_t purchaseOrderId) {
    if (!ctx.hasPermission(std::string(rbac::Permissions::kInventoryManage))) {
        return {false, InventoryErrorCode::Forbidden, "Missing permission: inventory.manage",
                std::nullopt};
    }
    if (purchaseOrderId == 0) {
        return {false, InventoryErrorCode::ValidationError, "purchaseOrderId must be positive",
                std::nullopt};
    }

    const auto res =
        repo_->cancelPurchaseOrder(ctx.restaurantId, ctx.userId, purchaseOrderId);
    if (res.status == repositories::InventoryRepoStatus::NotFound) {
        return {false, InventoryErrorCode::NotFound, "Purchase order not found", std::nullopt};
    }
    if (res.status != repositories::InventoryRepoStatus::Ok) {
        return {false, InventoryErrorCode::Conflict,
                res.detailMessage.empty() ? "Cannot cancel purchase order" : res.detailMessage,
                std::nullopt};
    }
    return {true, InventoryErrorCode::None, "", res.purchaseOrder};
}

}  // namespace restaurant::services
