#include "dto/JsonSerializers.h"

#include <utility>

namespace restaurant::dto {

Json::Value tableToJson(const models::DiningTableRecord &t) {
  Json::Value j;
  j["tableId"] = static_cast<Json::UInt64>(t.tableId);
  j["restaurantId"] = static_cast<Json::UInt64>(t.restaurantId);
  j["tableName"] = t.tableName;
  j["capacity"] = t.capacity;
  j["status"] = t.status;
  j["hasQrCode"] = t.hasQrCode;
  if (t.qrRotatedAt.has_value()) {
    j["qrRotatedAt"] = *t.qrRotatedAt;
  }
  j["openSessionCount"] = t.openSessionCount;
  j["createdAt"] = t.createdAt;
  j["updatedAt"] = t.updatedAt;
  return j;
}

Json::Value orderToJson(const models::OrderRecord &o) {
  Json::Value j;
  j["orderId"] = static_cast<Json::UInt64>(o.orderId);
  j["restaurantId"] = static_cast<Json::UInt64>(o.restaurantId);
  if (o.customerId.has_value()) {
    j["customerId"] = static_cast<Json::UInt64>(*o.customerId);
  }
  if (o.tableId.has_value()) {
    j["tableId"] = static_cast<Json::UInt64>(*o.tableId);
  }
  if (o.tableName.has_value()) {
    j["tableName"] = *o.tableName;
  }
  if (o.sessionId.has_value()) {
    j["sessionId"] = static_cast<Json::UInt64>(*o.sessionId);
  }
  j["orderNumber"] = o.orderNumber;
  j["orderSource"] = o.orderSource;
  j["status"] = o.status;
  j["paymentStatus"] = o.paymentStatus;
  j["hasInvoice"] = o.hasInvoice;
  j["subtotal"] = o.subtotal;
  j["taxAmount"] = o.taxAmount;
  j["discountAmount"] = o.discountAmount;
  j["totalAmount"] = o.totalAmount;
  j["currency"] = o.currency;
  if (o.notes.has_value()) {
    j["notes"] = *o.notes;
  }
  j["createdAt"] = o.createdAt;
  j["updatedAt"] = o.updatedAt;

  Json::Value itemsJson(Json::arrayValue);
  for (const auto &it : o.items) {
    Json::Value ij;
    ij["orderItemId"] = static_cast<Json::UInt64>(it.orderItemId);
    ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
    if (it.variantId.has_value()) {
      ij["variantId"] = static_cast<Json::UInt64>(*it.variantId);
    }
    ij["itemName"] = it.itemNameSnapshot;
    if (it.variantNameSnapshot.has_value()) {
      ij["variantName"] = *it.variantNameSnapshot;
    }
    ij["unitPrice"] = it.unitPriceSnapshot;
    ij["quantity"] = it.quantity;
    ij["lineTotal"] = it.lineTotal;
    if (it.notes.has_value()) {
      ij["notes"] = *it.notes;
    }
    Json::Value addonsJson(Json::arrayValue);
    for (const auto &ad : it.addons) {
      Json::Value aj;
      aj["orderItemAddonId"] = static_cast<Json::UInt64>(ad.orderItemAddonId);
      if (ad.addonId.has_value()) {
        aj["addonId"] = static_cast<Json::UInt64>(*ad.addonId);
      }
      aj["addonName"] = ad.addonNameSnapshot;
      aj["price"] = ad.priceSnapshot;
      addonsJson.append(std::move(aj));
    }
    ij["addons"] = std::move(addonsJson);
    itemsJson.append(std::move(ij));
  }
  j["items"] = std::move(itemsJson);

  Json::Value histJson(Json::arrayValue);
  for (const auto &h : o.statusHistory) {
    Json::Value hj;
    hj["historyId"] = static_cast<Json::UInt64>(h.historyId);
    if (h.oldStatus.has_value()) {
      hj["oldStatus"] = *h.oldStatus;
    }
    hj["newStatus"] = h.newStatus;
    if (h.changedByUserId.has_value()) {
      hj["changedByUserId"] = static_cast<Json::UInt64>(*h.changedByUserId);
    }
    if (h.reason.has_value()) {
      hj["reason"] = *h.reason;
    }
    hj["createdAt"] = h.createdAt;
    histJson.append(std::move(hj));
  }
  j["statusHistory"] = std::move(histJson);
  return j;
}

Json::Value invoiceToJson(const models::InvoiceRecord &inv) {
  Json::Value j;
  j["invoiceId"] = static_cast<Json::UInt64>(inv.invoiceId);
  j["restaurantId"] = static_cast<Json::UInt64>(inv.restaurantId);
  j["orderId"] = static_cast<Json::UInt64>(inv.orderId);
  j["orderNumber"] = inv.orderNumber;
  j["orderStatus"] = inv.orderStatus;
  j["paymentStatus"] = inv.paymentStatus;
  if (inv.tableName.has_value()) {
    j["tableName"] = *inv.tableName;
  }
  j["invoiceNumber"] = inv.invoiceNumber;
  j["subtotal"] = inv.subtotal;
  j["taxAmount"] = inv.taxAmount;
  j["discountAmount"] = inv.discountAmount;
  j["totalAmount"] = inv.totalAmount;
  j["currency"] = inv.currency ? Json::Value(*inv.currency) : Json::Value(Json::nullValue);
  j["status"] = inv.status;
  j["issuedAt"] = inv.issuedAt;
  if (inv.receiptFooter.has_value() && !inv.receiptFooter->empty()) {
    j["receiptFooter"] = *inv.receiptFooter;
  }

  Json::Value itemsJson(Json::arrayValue);
  for (const auto &it : inv.items) {
    Json::Value ij;
    ij["orderItemId"] = static_cast<Json::UInt64>(it.orderItemId);
    ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
    ij["itemName"] = it.itemNameSnapshot;
    if (it.variantNameSnapshot.has_value()) {
      ij["variantName"] = *it.variantNameSnapshot;
    }
    ij["unitPrice"] = it.unitPriceSnapshot;
    ij["quantity"] = it.quantity;
    ij["lineTotal"] = it.lineTotal;
    itemsJson.append(std::move(ij));
  }
  j["items"] = std::move(itemsJson);
  return j;
}

Json::Value paymentToJson(const models::PaymentRecord &p) {
  Json::Value j;
  j["paymentId"] = static_cast<Json::UInt64>(p.paymentId);
  j["restaurantId"] = static_cast<Json::UInt64>(p.restaurantId);
  j["orderId"] = static_cast<Json::UInt64>(p.orderId);
  if (p.invoiceId.has_value()) {
    j["invoiceId"] = static_cast<Json::UInt64>(*p.invoiceId);
  }
  j["orderNumber"] = p.orderNumber;
  j["method"] = p.method;
  j["provider"] = p.provider;
  if (p.providerOrderId.has_value()) {
    j["providerOrderId"] = *p.providerOrderId;
  }
  if (p.providerPaymentId.has_value()) {
    j["providerPaymentId"] = *p.providerPaymentId;
  }
  j["amount"] = p.amount;
  j["currency"] = p.currency;
  j["status"] = p.status;
  j["createdAt"] = p.createdAt;
  j["updatedAt"] = p.updatedAt;

  Json::Value evJson(Json::arrayValue);
  for (const auto &ev : p.events) {
    Json::Value ej;
    ej["eventId"] = static_cast<Json::UInt64>(ev.eventId);
    ej["providerEventId"] = ev.providerEventId;
    ej["eventType"] = ev.eventType;
    ej["processedAt"] = ev.processedAt;
    evJson.append(std::move(ej));
  }
  j["events"] = std::move(evJson);
  return j;
}

Json::Value ingredientToJson(const models::IngredientRecord &ing) {
  Json::Value j;
  j["ingredientId"] = static_cast<Json::UInt64>(ing.ingredientId);
  j["restaurantId"] = static_cast<Json::UInt64>(ing.restaurantId);
  j["name"] = ing.name;
  j["category"] = ing.category.has_value() ? Json::Value(*ing.category)
                                           : Json::Value(Json::nullValue);
  j["unit"] = ing.unit;
  j["currentQuantity"] = ing.currentQuantity;
  j["lowStockThreshold"] = ing.lowStockThreshold;
  j["isLowStock"] = ing.isLowStock;
  j["isActive"] = ing.isActive;
  j["createdAt"] = ing.createdAt;
  j["updatedAt"] = ing.updatedAt;
  return j;
}

Json::Value recipeIngredientToJson(const models::RecipeIngredientRecord &r) {
  Json::Value j;
  j["recipeId"] = static_cast<Json::UInt64>(r.recipeId);
  j["menuItemId"] = static_cast<Json::UInt64>(r.menuItemId);
  j["ingredientId"] = static_cast<Json::UInt64>(r.ingredientId);
  j["ingredientName"] = r.ingredientName;
  j["unit"] = r.unit;
  j["quantityRequired"] = r.quantityRequired;
  j["currentQuantity"] = r.currentQuantity;
  j["lowStockThreshold"] = r.lowStockThreshold;
  j["isActive"] = r.isActive;
  return j;
}

Json::Value inventoryTxToJson(const models::InventoryTransactionRecord &t) {
  Json::Value j;
  j["transactionId"] = static_cast<Json::UInt64>(t.transactionId);
  j["restaurantId"] = static_cast<Json::UInt64>(t.restaurantId);
  j["ingredientId"] = static_cast<Json::UInt64>(t.ingredientId);
  j["ingredientName"] = t.ingredientName;
  j["unit"] = t.unit;
  j["transactionType"] = t.transactionType;
  j["quantityDelta"] = t.quantityDelta;
  j["referenceType"] = t.referenceType.has_value()
                           ? Json::Value(*t.referenceType)
                           : Json::Value(Json::nullValue);
  j["referenceId"] = t.referenceId.has_value()
                         ? Json::Value(static_cast<Json::UInt64>(*t.referenceId))
                         : Json::Value(Json::nullValue);
  j["notes"] =
      t.notes.has_value() ? Json::Value(*t.notes) : Json::Value(Json::nullValue);
  j["createdByUserId"] =
      t.createdByUserId.has_value()
          ? Json::Value(static_cast<Json::UInt64>(*t.createdByUserId))
          : Json::Value(Json::nullValue);
  j["createdAt"] = t.createdAt;
  return j;
}

Json::Value supplierToJson(const models::SupplierRecord &s) {
  Json::Value j;
  j["supplierId"] = static_cast<Json::UInt64>(s.supplierId);
  j["restaurantId"] = static_cast<Json::UInt64>(s.restaurantId);
  j["name"] = s.name;
  j["phone"] =
      s.phone.has_value() ? Json::Value(*s.phone) : Json::Value(Json::nullValue);
  j["email"] =
      s.email.has_value() ? Json::Value(*s.email) : Json::Value(Json::nullValue);
  j["address"] = s.address.has_value() ? Json::Value(*s.address)
                                       : Json::Value(Json::nullValue);
  j["createdAt"] = s.createdAt;
  return j;
}

Json::Value purchaseOrderToJson(const models::PurchaseOrderRecord &po) {
  Json::Value j;
  j["purchaseOrderId"] = static_cast<Json::UInt64>(po.purchaseOrderId);
  j["restaurantId"] = static_cast<Json::UInt64>(po.restaurantId);
  j["supplierId"] = static_cast<Json::UInt64>(po.supplierId);
  j["supplierName"] = po.supplierName;
  j["status"] = po.status;
  j["totalAmount"] = po.totalAmount;
  j["createdAt"] = po.createdAt;
  j["receivedAt"] = po.receivedAt.has_value() ? Json::Value(*po.receivedAt)
                                              : Json::Value(Json::nullValue);
  Json::Value itemsArr(Json::arrayValue);
  for (const auto &it : po.items) {
    Json::Value ij;
    ij["purchaseOrderItemId"] =
        static_cast<Json::UInt64>(it.purchaseOrderItemId);
    ij["ingredientId"] = static_cast<Json::UInt64>(it.ingredientId);
    ij["ingredientName"] = it.ingredientName;
    ij["unit"] = it.unit;
    ij["quantity"] = it.quantity;
    ij["unitCost"] = it.unitCost;
    itemsArr.append(std::move(ij));
  }
  j["items"] = std::move(itemsArr);
  return j;
}

} // namespace restaurant::dto
