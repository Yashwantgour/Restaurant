#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace restaurant::models {

struct MenuCategoryRecord {
    std::uint64_t categoryId{0};
    std::uint64_t restaurantId{0};
    std::string name;
    int displayOrder{0};
    bool isActive{true};
    std::string createdAt;
    std::string updatedAt;
};

struct ItemVariantRecord {
    std::uint64_t variantId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t itemId{0};
    std::string name;
    std::string priceDelta{"0.00"};
    bool isActive{true};
};

struct AddOnRecord {
    std::uint64_t addonId{0};
    std::uint64_t restaurantId{0};
    std::string name;
    std::string price{"0.00"};
    bool isActive{true};
};

struct MenuItemRecord {
    std::uint64_t itemId{0};
    std::uint64_t restaurantId{0};
    std::uint64_t categoryId{0};
    std::string categoryName;
    std::string name;
    std::optional<std::string> description;
    std::string price{"0.00"};
    std::optional<std::string> imageUrl;
    std::string availabilityStatus{"AVAILABLE"};
    std::string dietaryLabel{"VEG"};
    std::string createdAt;
    std::string updatedAt;
    std::vector<ItemVariantRecord> variants;
    std::vector<AddOnRecord> addOns;
};

struct CreateCategoryInput {
    std::string name;
    int displayOrder{0};
    bool isActive{true};
};

struct UpdateCategoryInput {
    std::optional<std::string> name;
    std::optional<int> displayOrder;
    std::optional<bool> isActive;
};

struct CreateMenuItemInput {
    std::uint64_t categoryId{0};
    std::string name;
    std::optional<std::string> description;
    std::string price{"0.00"};
    std::optional<std::string> imageUrl;
    std::string availabilityStatus{"AVAILABLE"};
    std::string dietaryLabel{"VEG"};
};

struct UpdateMenuItemInput {
    std::optional<std::uint64_t> categoryId;
    std::optional<std::string> name;
    std::optional<std::string> description;
    std::optional<std::string> price;
    std::optional<std::string> imageUrl;
    std::optional<std::string> availabilityStatus;
    std::optional<std::string> dietaryLabel;
};

struct CreateVariantInput {
    std::string name;
    std::string priceDelta{"0.00"};
    bool isActive{true};
};

struct UpdateVariantInput {
    std::optional<std::string> name;
    std::optional<std::string> priceDelta;
    std::optional<bool> isActive;
};

struct CreateAddOnInput {
    std::string name;
    std::string price{"0.00"};
    bool isActive{true};
};

struct UpdateAddOnInput {
    std::optional<std::string> name;
    std::optional<std::string> price;
    std::optional<bool> isActive;
};

}  // namespace restaurant::models
