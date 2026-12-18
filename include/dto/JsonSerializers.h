#pragma once

#include "models/Order.h"
#include "models/Table.h"

#include <json/json.h>

namespace restaurant::dto {

Json::Value tableToJson(const models::DiningTableRecord& t);
Json::Value orderToJson(const models::OrderRecord& o);

}  // namespace restaurant::dto
