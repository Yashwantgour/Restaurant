#pragma once

#include "models/Billing.h"
#include "models/Order.h"
#include "models/Table.h"

#include <json/json.h>

namespace restaurant::dto {

Json::Value tableToJson(const models::DiningTableRecord &t);
Json::Value orderToJson(const models::OrderRecord &o);
Json::Value invoiceToJson(const models::InvoiceRecord &inv);
Json::Value paymentToJson(const models::PaymentRecord &p);

} // namespace restaurant::dto
