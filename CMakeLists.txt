cmake_minimum_required(VERSION 3.20)
project(restaurant_saas VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Drogon CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/docker/billing-grants.conf" BILLING_GRANT_POLICY)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/docker/billing-catalog.sql" BILLING_CATALOG_QUERY)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/docker/billing-catalog.expected" BILLING_CATALOG_EXPECTED)
if(NOT BILLING_CATALOG_EXPECTED MATCHES "migration:017" OR
   NOT BILLING_CATALOG_EXPECTED MATCHES "migration:016" OR
   NOT BILLING_CATALOG_EXPECTED MATCHES "table:password_reset_otps" OR
   NOT BILLING_CATALOG_EXPECTED MATCHES "migration:015" OR
   NOT BILLING_CATALOG_EXPECTED MATCHES "trigger:billing015_refund_gate" OR
   NOT BILLING_CATALOG_EXPECTED MATCHES "routine:billing015_refund_decide")
    message(FATAL_ERROR "Run scripts/prepare-complete-catalog.ps1 before building migration 017")
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    docker/billing-grants.conf docker/billing-catalog.sql docker/billing-catalog.expected)
configure_file(include/config/BillingGrantPolicy.h.in generated/BillingGrantPolicy.h @ONLY)

add_library(restaurant_core STATIC
    src/config/AppConfig.cpp
    src/repositories/BillingCatalog.cpp
    src/utils/Logger.cpp
    src/utils/Crypto.cpp
    src/utils/PasswordHasher.cpp
    src/utils/JwtService.cpp
    src/middleware/RateLimiter.cpp
    src/middleware/TenantMiddleware.cpp
    src/middleware/Rbac.cpp
    src/middleware/PlatformAuthMiddleware.cpp
    src/validators/AuthValidator.cpp
    src/validators/MenuValidator.cpp
    src/validators/RestaurantValidator.cpp
    src/services/EmailSender.cpp
    src/services/AuthService.cpp
    src/services/MenuService.cpp
    src/services/RestaurantService.cpp
    src/services/EmployeeService.cpp
    src/services/TableService.cpp
    src/services/PublicOrderService.cpp
    src/services/OrderService.cpp
    src/services/KitchenEventHub.cpp
    src/services/KitchenService.cpp
    src/services/WaiterService.cpp
    src/services/BillingService.cpp
    src/services/InventoryService.cpp
    src/services/ReportService.cpp
    src/services/SubscriptionService.cpp
    src/services/PlatformAdminService.cpp
    src/dto/JsonSerializers.cpp
    src/repositories/Database.cpp
    src/repositories/AuthRepository.cpp
    src/repositories/TenantRepository.cpp
    src/repositories/PlatformRoleRepository.cpp
    src/repositories/RestaurantRepository.cpp
    src/repositories/EmployeeRepository.cpp
    src/repositories/MenuRepository.cpp
    src/repositories/TableRepository.cpp
    src/repositories/PublicOrderRepository.cpp
    src/repositories/OrderSqlHelper.cpp
    src/repositories/OrderRepository.cpp
    src/repositories/KitchenRepository.cpp
    src/repositories/BillingRepository.cpp
    src/repositories/InventoryRepository.cpp
    src/repositories/ReportRepository.cpp
    src/repositories/SubscriptionRepository.cpp
    src/repositories/PlatformAdminRepository.cpp
    src/controllers/HealthController.cpp
    src/controllers/AuthController.cpp
    src/controllers/RestaurantController.cpp
    src/controllers/RbacController.cpp
    src/controllers/EmployeeController.cpp
    src/controllers/MenuController.cpp
    src/controllers/TableController.cpp
    src/controllers/PublicOrderController.cpp
    src/controllers/OrderController.cpp
    src/controllers/KitchenController.cpp
    src/controllers/KitchenWebSocketController.cpp
    src/controllers/WaiterController.cpp
    src/controllers/WaiterWebSocketController.cpp
    src/controllers/BillingController.cpp
    src/controllers/InventoryController.cpp
    src/controllers/ReportsController.cpp
    src/controllers/SubscriptionController.cpp
    src/controllers/PlatformAdminController.cpp
)

target_include_directories(restaurant_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_include_directories(restaurant_core PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

target_link_libraries(restaurant_core PUBLIC
    Drogon::Drogon
    OpenSSL::Crypto
    argon2
    PRIVATE CURL::libcurl
)

target_compile_options(restaurant_core PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
    $<$<CXX_COMPILER_ID:MSVC>:/W4>
)

add_executable(restaurant_saas
    src/main.cpp
)

target_link_libraries(restaurant_saas PRIVATE
    restaurant_core
)

target_compile_options(restaurant_saas PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
    $<$<CXX_COMPILER_ID:MSVC>:/W4>
)

add_executable(restaurant-bootstrap-admin src/cli/BootstrapSuperAdmin.cpp)
target_link_libraries(restaurant-bootstrap-admin PRIVATE restaurant_core)

option(BUILD_TESTING "Build unit and integration tests" ON)
if(BUILD_TESTING)
    enable_testing()
    find_package(GTest CONFIG QUIET)
    if(NOT GTest_FOUND)
        find_package(GTest MODULE QUIET)
    endif()
    if(GTest_FOUND)
        add_executable(restaurant_tests
            tests/unit/test_foundation.cpp
            tests/unit/test_auth.cpp
            tests/unit/test_tenant_isolation.cpp
            tests/unit/test_rbac.cpp
            tests/unit/test_restaurant.cpp
            tests/unit/test_employee.cpp
            tests/unit/test_menu.cpp
            tests/unit/test_tables.cpp
            tests/unit/test_public_orders.cpp
            tests/unit/test_orders.cpp
            tests/unit/test_kitchen.cpp
            tests/unit/test_waiter.cpp
            tests/unit/test_billing.cpp
            tests/unit/test_inventory.cpp
            tests/unit/test_reports.cpp
            tests/unit/test_subscriptions.cpp
            tests/unit/test_platform_admin.cpp
            tests/security/test_security_audit.cpp
            tests/concurrency/test_concurrency_audit.cpp
        )
        target_link_libraries(restaurant_tests PRIVATE
            restaurant_core
            GTest::gtest_main
        )
        target_compile_options(restaurant_tests PRIVATE
            $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
        )
        include(GoogleTest)
        gtest_discover_tests(restaurant_tests)
    else()
        message(WARNING "GoogleTest not found; skipping test target build")
    endif()
endif()
