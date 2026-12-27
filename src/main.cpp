
#include "config/AppConfig.h"
#include "controllers/AuthController.h"
#include "controllers/BillingController.h"
#include "controllers/EmployeeController.h"
#include "controllers/HealthController.h"
#include "controllers/InventoryController.h"
#include "controllers/KitchenController.h"
#include "controllers/KitchenWebSocketController.h"
#include "controllers/MenuController.h"
#include "controllers/OrderController.h"
#include "controllers/PlatformAdminController.h"
#include "controllers/PublicOrderController.h"
#include "controllers/RbacController.h"
#include "controllers/ReportsController.h"
#include "controllers/RestaurantController.h"
#include "controllers/SubscriptionController.h"
#include "controllers/TableController.h"
#include "controllers/WaiterController.h"
#include "controllers/WaiterWebSocketController.h"
#include "middleware/PlatformAuthMiddleware.h"
#include "middleware/RateLimiter.h"
#include "middleware/TenantMiddleware.h"
#include "repositories/AuthRepository.h"
#include "repositories/BillingCatalog.h"
#include "repositories/BillingRepository.h"
#include "repositories/Database.h"
#include "repositories/EmployeeRepository.h"
#include "repositories/InventoryRepository.h"
#include "repositories/KitchenRepository.h"
#include "repositories/MenuRepository.h"
#include "repositories/OrderRepository.h"
#include "repositories/PlatformAdminRepository.h"
#include "repositories/PlatformRoleRepository.h"
#include "repositories/PublicOrderRepository.h"
#include "repositories/ReportRepository.h"
#include "repositories/RestaurantRepository.h"
#include "repositories/SubscriptionRepository.h"
#include "repositories/TableRepository.h"
#include "repositories/TenantRepository.h"
#include "services/AuthService.h"
#include "services/BillingService.h"
#include "services/EmailSender.h"
#include "services/EmployeeService.h"
#include "services/InventoryService.h"
#include "services/KitchenEventHub.h"
#include "services/KitchenService.h"
#include "services/MenuService.h"
#include "services/OrderService.h"
#include "services/PlatformAdminService.h"
#include "services/PublicOrderService.h"
#include "services/ReportService.h"
#include "services/RestaurantService.h"
#include "services/SubscriptionService.h"
#include "services/TableService.h"
#include "services/WaiterService.h"
#include "utils/JwtService.h"
#include "utils/Logger.h"
#include "utils/PasswordHasher.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_set>

namespace {

constexpr char kCustomerLandingPattern[] =
    R"(^/(?:customer(?:/index\.html|/)?|menu/[a-z0-9-]+/?)$)";

std::string normalizePathForCustomerRoutes(const std::string &path) {
  if (!path.starts_with('/') || path.find('\\') != std::string::npos ||
      (path.find("//") == std::string::npos && path.find("/.") == std::string::npos)) {
    return path;
  }
  // Keep a single root even when the incoming path starts with repeated slashes.
  return std::filesystem::path("/." + path).lexically_normal().generic_string();
}

std::unordered_set<std::string> parseAllowedOrigins(const std::string &csv) {
  std::unordered_set<std::string> origins;
  std::stringstream ss(csv);
  std::string item;
  while (std::getline(ss, item, ',')) {
    const auto first = item.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
      continue;
    }
    const auto last = item.find_last_not_of(" \t\r\n");
    std::string trimmed = item.substr(first, last - first + 1);
    if (trimmed != "*") {
      origins.insert(std::move(trimmed));
    }
  }
  return origins;
}

void appendVaryHeader(const drogon::HttpResponsePtr &resp, const std::string &token) {
  const std::string existing = resp->getHeader("Vary");
  if (existing.empty()) {
    resp->addHeader("Vary", token);
    return;
  }
  if (existing.find(token) == std::string::npos) {
    resp->addHeader("Vary", existing + ", " + token);
  }
}

void applySecurityAndCorsHeaders(
    const drogon::HttpRequestPtr &req, const drogon::HttpResponsePtr &resp,
    const std::unordered_set<std::string> &allowedOrigins) {
  resp->addHeader("X-Content-Type-Options", "nosniff");
  resp->addHeader("X-Frame-Options", "SAMEORIGIN");
  auto path = normalizePathForCustomerRoutes(req->path());
  std::transform(path.begin(), path.end(), path.begin(),
                 [](unsigned char ch) { return std::tolower(ch); });
  const bool customerRequest = path == "/customer" || path.starts_with("/customer/") ||
                               path.starts_with("/menu/") || path.starts_with("/api/v1/public/");
  resp->addHeader("Referrer-Policy", customerRequest ? "no-referrer" : "strict-origin-when-cross-origin");
  resp->addHeader("Permissions-Policy", "geolocation=(), microphone=(), camera=()");
  appendVaryHeader(resp, "Origin");
  const std::string origin = req->getHeader("Origin");
  if (!origin.empty() && allowedOrigins.find(origin) != allowedOrigins.end()) {
    resp->addHeader("Access-Control-Allow-Origin", origin);
    resp->addHeader("Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS");
    resp->addHeader("Access-Control-Allow-Headers",
                    "Authorization, Content-Type, X-Restaurant-Id, X-Session-Token, "
                    "Idempotency-Key, X-Order-Recovery-Token, X-QR-Token");
    resp->addHeader("Access-Control-Max-Age", "600");
  }
}

drogon::HttpResponsePtr
buildJsonErrorResponse(drogon::HttpStatusCode statusCode,
                       const std::string &code, const std::string &message) {
  Json::Value payload;
  payload["error"]["code"] = code;
  payload["error"]["message"] = message;
  auto resp = drogon::HttpResponse::newHttpJsonResponse(payload);
  resp->setStatusCode(statusCode);
  return resp;
}

} // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--catalog-verifier") {
    return restaurant::repositories::runBillingCatalogVerifier();
  }
  using restaurant::config::AppConfig;
  using restaurant::controllers::HealthController;
  using restaurant::utils::Logger;

  AppConfig cfg;
  try {
    cfg = AppConfig::loadFromEnv();
  } catch (const std::exception &ex) {
    std::cerr << "Configuration error: " << ex.what() << '\n';
    return 1;
  }

  if (!cfg.hasSeparateDatabaseIdentities()) {
    std::cerr << "Configuration error: distinct runtime, billing and migration database identities are required\n";
    return 1;
  }

  auto &logger = Logger::instance();
  logger.setLevelFromString(cfg.logLevel);
  logger.info("Main", "Starting restaurant-saas in '" + cfg.appEnv +
                          "' mode on " + cfg.appHost + ":" +
                          std::to_string(cfg.appPort));

  HealthController::setEnvironment(cfg.appEnv);
  auto database =
      std::make_shared<restaurant::repositories::DrogonDatabase>("default");
  HealthController::setDatabaseProbe(database);

  auto &app = drogon::app();
  app.addListener(cfg.appHost, cfg.appPort);
  app.setThreadNum(cfg.appThreads);
  app.setServerHeaderField("restaurant-saas");
  app.addDbClient(
      restaurant::repositories::DrogonDatabase::buildMysqlConfig(cfg));
  auto billingDatabase = std::make_shared<restaurant::repositories::DrogonDatabase>("billing");
  auto billingConfig = restaurant::repositories::DrogonDatabase::buildMysqlConfig(cfg, "billing");
  billingConfig.username = cfg.dbBillingUser;
  billingConfig.password = cfg.dbBillingPassword;
  app.addDbClient(billingConfig);

  const auto schemaReady = std::make_shared<std::atomic<bool>>(false);
  app.registerHandler("/api/v1/live",
      [](const drogon::HttpRequestPtr&, std::function<void(const drogon::HttpResponsePtr&)>&& callback) {
        auto response = drogon::HttpResponse::newHttpResponse();
        response->setStatusCode(drogon::k200OK);
        callback(response);
      }, {drogon::Get});
  app.registerPreRoutingAdvice(
      [schemaReady](const drogon::HttpRequestPtr& request, drogon::AdviceCallback&& deny,
                    drogon::AdviceChainCallback&& next) {
        if (request->path() == "/api/v1/live" || schemaReady->load()) {
          next();
        } else {
          deny(buildJsonErrorResponse(drogon::k503ServiceUnavailable, "SCHEMA_UNAVAILABLE",
                                      "Billing database security checks have not passed"));
        }
      });
  std::jthread securityCheck;
  app.registerBeginningAdvice([database, billingDatabase, &cfg, schemaReady, &securityCheck] {
    securityCheck = std::jthread([database, billingDatabase, &cfg, schemaReady](std::stop_token stop) {
      for (int attempt = 0; attempt < 6 && !stop.stop_requested(); ++attempt) {
        try {
          if (restaurant::repositories::verifyBillingDatabase(database->client(), billingDatabase->client(), cfg)) {
            schemaReady->store(true);
            return;
          }
        } catch (const std::exception&) {
          // Credentials and SQL errors are deliberately excluded from the readiness diagnostic.
        }
        if (attempt < 5 && !stop.stop_requested()) std::this_thread::sleep_for(std::chrono::seconds(1));
      }
      Logger::instance().error("Main", "Billing database readiness rejected schema, identity or privileges");
    });
  });

  auto authRepo =
      std::make_shared<restaurant::repositories::MySqlAuthRepository>(billingDatabase);
  auto passwordHasher =
      std::make_shared<restaurant::utils::Argon2idPasswordHasher>();
  auto jwtService = std::make_shared<restaurant::utils::JwtService>(
      cfg.jwtAccessSecret, cfg.accessTokenTtlMinutes);
  std::shared_ptr<restaurant::services::IEmailSender> emailSender;
  try {
    if (cfg.smtp.host.empty()) {
      emailSender = std::make_shared<restaurant::services::LoggingEmailSender>();
    } else {
      emailSender = std::make_shared<restaurant::services::SmtpEmailSender>(cfg.smtp);
    }
  } catch (const std::exception&) {
    logger.error("Main", "Email transport initialization failed. Check SMTP settings.");
    return 1;
  }
  auto authService = std::make_shared<restaurant::services::AuthService>(
      authRepo, passwordHasher, jwtService, emailSender, cfg.frontendBaseUrl,
      cfg.jwtAccessSecret, cfg.refreshTokenTtlDays);
  auto rateLimiter = std::make_shared<restaurant::middleware::RateLimiter>(
      cfg.authRateLimitPerMinute, std::chrono::seconds(60));
  restaurant::controllers::AuthController::setDependencies(
      authService, jwtService, rateLimiter);

  auto tenantRepo =
      std::make_shared<restaurant::repositories::MySqlTenantRepository>(
          database);
  auto tenantMiddleware =
      std::make_shared<restaurant::middleware::TenantMiddleware>(jwtService,
                                                                 tenantRepo);
  auto restaurantRepo =
      std::make_shared<restaurant::repositories::MySqlRestaurantRepository>(
          database);
  auto restaurantService =
      std::make_shared<restaurant::services::RestaurantService>(restaurantRepo);
  restaurant::controllers::RestaurantController::setDependencies(
      tenantMiddleware, restaurantService);

  auto employeeRepo =
      std::make_shared<restaurant::repositories::MySqlEmployeeRepository>(
          billingDatabase);
  auto employeeService =
      std::make_shared<restaurant::services::EmployeeService>(
          employeeRepo, passwordHasher, emailSender, cfg.frontendBaseUrl);
  restaurant::controllers::EmployeeController::setDependencies(tenantMiddleware,
                                                               employeeService);

  auto menuRepo =
      std::make_shared<restaurant::repositories::MySqlMenuRepository>(database);
  auto menuService =
      std::make_shared<restaurant::services::MenuService>(menuRepo);
  restaurant::controllers::MenuController::setDependencies(tenantMiddleware,
                                                           menuService);

  auto tableRepo =
      std::make_shared<restaurant::repositories::MySqlTableRepository>(
          database);
  auto tableService = std::make_shared<restaurant::services::TableService>(
      tableRepo, cfg.frontendBaseUrl);
  restaurant::controllers::TableController::setDependencies(
      tenantMiddleware, tableService, rateLimiter);

  auto kitchenEventHub =
      std::make_shared<restaurant::services::KitchenEventHub>();
  auto kitchenRepo =
      std::make_shared<restaurant::repositories::MySqlKitchenRepository>(
          database);
  auto kitchenService = std::make_shared<restaurant::services::KitchenService>(
      kitchenRepo, kitchenEventHub);
  restaurant::controllers::KitchenController::setDependencies(
      tenantMiddleware, kitchenService, rateLimiter);
  restaurant::controllers::KitchenWebSocketController::setDependencies(
      tenantMiddleware, kitchenService, kitchenEventHub);

  auto publicOrderRepo =
      std::make_shared<restaurant::repositories::MySqlPublicOrderRepository>(
          database);
  auto publicOrderService =
      std::make_shared<restaurant::services::PublicOrderService>(
          publicOrderRepo, cfg.jwtAccessSecret, kitchenEventHub, kitchenRepo);
  restaurant::controllers::PublicOrderController::setDependencies(
      publicOrderService, rateLimiter);

  auto orderRepo =
      std::make_shared<restaurant::repositories::MySqlOrderRepository>(
          database);
  auto orderService = std::make_shared<restaurant::services::OrderService>(
      orderRepo, kitchenEventHub, kitchenRepo);
  restaurant::controllers::OrderController::setDependencies(
      tenantMiddleware, orderService, rateLimiter);

  auto waiterService = std::make_shared<restaurant::services::WaiterService>(
      tableService, orderService);
  restaurant::controllers::WaiterController::setDependencies(
      tenantMiddleware, waiterService, rateLimiter);
  restaurant::controllers::WaiterWebSocketController::setDependencies(
      tenantMiddleware, waiterService, kitchenEventHub);

  auto billingRepo =
      std::make_shared<restaurant::repositories::MySqlBillingRepository>(
          billingDatabase);
  auto billingService = std::make_shared<restaurant::services::BillingService>(
      billingRepo, orderRepo, cfg.paymentWebhookSecret, cfg.paymentProviderAccountId);
  restaurant::controllers::BillingController::setDependencies(
      tenantMiddleware, billingService, rateLimiter);

  auto inventoryRepo =
      std::make_shared<restaurant::repositories::MySqlInventoryRepository>(
          database);
  auto inventoryService =
      std::make_shared<restaurant::services::InventoryService>(inventoryRepo);
  restaurant::controllers::InventoryController::setDependencies(
      tenantMiddleware, inventoryService, rateLimiter);

  auto reportRepo =
      std::make_shared<restaurant::repositories::MySqlReportRepository>(
          database);
  auto reportService =
      std::make_shared<restaurant::services::ReportService>(reportRepo);
  restaurant::controllers::ReportsController::setDependencies(
      tenantMiddleware, reportService, rateLimiter);

  auto subscriptionRepo =
      std::make_shared<restaurant::repositories::MySqlSubscriptionRepository>(
          database);
  auto subscriptionService =
      std::make_shared<restaurant::services::SubscriptionService>(
          subscriptionRepo);
  restaurant::controllers::SubscriptionController::setDependencies(
      tenantMiddleware, subscriptionService, rateLimiter);

  auto platformRepo =
      std::make_shared<restaurant::repositories::MySqlPlatformRoleRepository>(
          database);
  auto platformAuth =
      std::make_shared<restaurant::middleware::PlatformAuthMiddleware>(
          jwtService, platformRepo);
  restaurant::controllers::RbacController::setDependencies(
      jwtService, tenantMiddleware, platformAuth, platformRepo);

  auto platformAdminRepo =
      std::make_shared<restaurant::repositories::MySqlPlatformAdminRepository>(
          billingDatabase);
  auto platformAdminService =
      std::make_shared<restaurant::services::PlatformAdminService>(
          platformAdminRepo);
  restaurant::controllers::PlatformAdminController::setDependencies(
      platformAuth, platformAdminService, rateLimiter);

  logger.info("Main", "Configured MySQL client pool for " + cfg.dbHost + ":" +
                          std::to_string(cfg.dbPort) + "/" + cfg.dbName +
                          " (pool_size=" + std::to_string(cfg.dbPoolSize) +
                          ")");

  if (cfg.logLevel == "debug") {
    app.setLogLevel(trantor::Logger::kDebug);
  } else if (cfg.logLevel == "warn") {
    app.setLogLevel(trantor::Logger::kWarn);
  } else if (cfg.logLevel == "error") {
    app.setLogLevel(trantor::Logger::kError);
  } else {
    app.setLogLevel(trantor::Logger::kInfo);
  }

  const auto allowedOrigins = parseAllowedOrigins(cfg.corsAllowedOrigins);

  app.registerSyncAdvice(
      [allowedOrigins](const drogon::HttpRequestPtr &req) -> drogon::HttpResponsePtr {
        if (req->method() == drogon::Options) {
          auto resp = drogon::HttpResponse::newHttpResponse();
          const std::string origin = req->getHeader("Origin");
          if (!origin.empty() && allowedOrigins.find(origin) == allowedOrigins.end()) {
            resp->setStatusCode(drogon::k403Forbidden);
            applySecurityAndCorsHeaders(req, resp, allowedOrigins);
            return resp;
          }
          resp->setStatusCode(drogon::k204NoContent);
          applySecurityAndCorsHeaders(req, resp, allowedOrigins);
          return resp;
        }
        return nullptr;
      });

  app.registerPostHandlingAdvice(
      [allowedOrigins](const drogon::HttpRequestPtr &req,
                       const drogon::HttpResponsePtr &resp) {
        if (resp) {
          applySecurityAndCorsHeaders(req, resp, allowedOrigins);
        }
      });

  if (std::filesystem::exists("./frontend")) {
    app.setDocumentRoot("./frontend");
    app.registerPreRoutingAdvice([](const drogon::HttpRequestPtr &req) {
      auto path = normalizePathForCustomerRoutes(req->path());
      if (path == req->path()) {
        return;
      }
      static const std::regex customerLanding(kCustomerLandingPattern, std::regex::icase);
      if (std::regex_match(path, customerLanding)) {
        req->setPath(std::move(path));
      }
    });
    app.registerHandlerViaRegex(
        kCustomerLandingPattern,
        [](const drogon::HttpRequestPtr &,
           std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
          auto response = drogon::HttpResponse::newFileResponse("./templates/customer/index.html");
          response->addHeader("Cache-Control", "no-store");
          callback(response);
        },
        {drogon::Get});
  }

  app.setCustom404Page(
      buildJsonErrorResponse(drogon::k404NotFound, "NOT_FOUND",
                             "The requested resource was not found"));

  app.setExceptionHandler(
      [](const std::exception &ex, const drogon::HttpRequestPtr &req,
         std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        Logger::instance().error("ExceptionHandler", "Unhandled exception on " +
                                                         req->path() + ": " +
                                                         ex.what());
        callback(buildJsonErrorResponse(
            drogon::k500InternalServerError, "INTERNAL_ERROR",
            "An unexpected internal error occurred"));
      });

  logger.info("Main", "HTTP server initialized; entering event loop");
  app.run();
  logger.info("Main", "Server shut down gracefully");
  return 0;
}
