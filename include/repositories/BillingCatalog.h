#pragma once

#include "config/AppConfig.h"
#include <drogon/orm/DbClient.h>

namespace restaurant::repositories {

bool verifyBillingCatalog(const drogon::orm::DbClientPtr& runtime,
                          const drogon::orm::DbClientPtr& billing,
                          const config::AppConfig& cfg);
int runBillingCatalogVerifier();

}
