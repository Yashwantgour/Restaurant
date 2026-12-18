#pragma once

#include "models/Billing.h"
#include "models/Inventory.h"
#include "models/Order.h"
#include "models/Table.h"

#include <json/json.h>

namespace restaurant::dto {

Json::Value tableToJson(const models::DiningTableRecord &t);
Json::Value orderToJson(const models::OrderRecord &o);
Json::Value invoiceToJson(const models::InvoiceRecord &inv);
Json::Value paymentToJson(const models::PaymentRecord &p);
Json::Value ingredientToJson(const models::IngredientRecord &ing);
Json::Value recipeIngredientToJson(const models::RecipeIngredientRecord &r);
Json::Value inventoryTxToJson(const models::InventoryTransactionRecord &t);
Json::Value supplierToJson(const models::SupplierRecord &s);
Json::Value purchaseOrderToJson(const models::PurchaseOrderRecord &po);

} // namespace restaurant::dto
