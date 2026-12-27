#pragma once
#include <map>
#include <string>

namespace restaurant::models {

// All subscription tiers include the restaurant's operational core.
// Inventory also includes suppliers/purchase orders. Reports requires
// inventory access because the reports API includes inventory analytics.
inline std::map<std::string, bool> normalizePlanFeatures(
    std::map<std::string, bool> features) {
    features["qr_ordering"] = true;
    features["kds"] = true;
    features["waiter"] = true;
    features["pos_cash"] = true;
    const bool inventory = features["inventory"];
    features["inventory"] = inventory;
    features["reports"] = inventory && features["reports"];
    return features;
}
}  // namespace restaurant::models
