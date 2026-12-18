-- Migration 005: Baseline Subscription Plans and RBAC Role/Permission Matrix
-- Idempotent seed safe for repeated execution.

SET NAMES utf8mb4;
SET time_zone = '+00:00';

-- Default SaaS Plans (Every new owner receives FREE atomically during registration)
INSERT INTO plans (plan_code, plan_name, price, billing_cycle, max_employees, max_tables, max_menu_items, features_json, is_active)
VALUES
    ('FREE', 'Free', 0.00, 'FREE', 5, 10, 50,
     JSON_OBJECT('qr_ordering', true, 'kds', true, 'pos_cash', true, 'inventory', true, 'reports', true), 1),
    ('PRO', 'Pro', 29.00, 'MONTHLY', 50, 100, 1000,
     JSON_OBJECT('qr_ordering', true, 'kds', true, 'pos_cash', true, 'inventory', true, 'reports', true, 'priority_support', true), 1)
ON DUPLICATE KEY UPDATE
    plan_name = VALUES(plan_name),
    price = VALUES(price),
    max_employees = VALUES(max_employees),
    max_tables = VALUES(max_tables),
    max_menu_items = VALUES(max_menu_items),
    features_json = VALUES(features_json),
    is_active = VALUES(is_active);

-- RBAC Roles
INSERT IGNORE INTO roles (role_code, description) VALUES
    ('SUPER_ADMIN', 'Platform administrator managing tenants, plans, and platform metrics'),
    ('OWNER', 'Full control over their restaurant workspace'),
    ('MANAGER', 'Operational and staff management within assigned restaurant'),
    ('WAITER', 'Table status, dining sessions, and order placement/serving'),
    ('CHEF', 'Kitchen display tickets and preparation status transitions'),
    ('CASHIER', 'Invoice generation, checkout, and payment settlement'),
    ('INVENTORY_MANAGER', 'Ingredients, recipes, suppliers, purchase orders, and stock movements');

-- RBAC Permissions
INSERT IGNORE INTO permissions (permission_code, description) VALUES
    ('platform.restaurants.manage', 'List, suspend, and reactivate tenant restaurants'),
    ('platform.plans.manage', 'Create and update SaaS subscription plans'),
    ('platform.metrics.read', 'Read platform-wide metrics and audit logs'),
    ('restaurant.settings.manage', 'Read and update restaurant profile and settings'),
    ('employees.read', 'List restaurant staff members'),
    ('employees.manage', 'Invite, update role, activate/deactivate, and remove staff'),
    ('menu.read', 'View restaurant menu catalog'),
    ('menu.manage', 'Create, update, and toggle menu categories, items, variants, and add-ons'),
    ('tables.read', 'View tables and dining sessions'),
    ('tables.manage', 'Create/update tables, rotate QR tokens, and close sessions'),
    ('orders.read', 'View restaurant orders'),
    ('orders.create', 'Create orders on behalf of tables/customers'),
    ('orders.serve', 'Mark ready orders as served or update waiter-facing status'),
    ('orders.cancel', 'Cancel eligible orders'),
    ('kitchen.read', 'View live kitchen tickets'),
    ('kitchen.update', 'Accept, start, and mark kitchen tickets ready'),
    ('billing.read', 'View invoices and payment records'),
    ('billing.manage', 'Generate invoices and record payment settlements'),
    ('inventory.read', 'View ingredients, recipes, suppliers, and stock alerts'),
    ('inventory.manage', 'Manage ingredients, recipes, purchase orders, and stock adjustments'),
    ('reports.read', 'View restaurant sales, order, and inventory reports');

-- Role -> Permission Matrix
INSERT IGNORE INTO role_permissions (role_code, permission_code) VALUES
    -- SUPER_ADMIN (Platform scope only)
    ('SUPER_ADMIN', 'platform.restaurants.manage'),
    ('SUPER_ADMIN', 'platform.plans.manage'),
    ('SUPER_ADMIN', 'platform.metrics.read'),

    -- OWNER (Full restaurant scope)
    ('OWNER', 'restaurant.settings.manage'),
    ('OWNER', 'employees.read'),
    ('OWNER', 'employees.manage'),
    ('OWNER', 'menu.read'),
    ('OWNER', 'menu.manage'),
    ('OWNER', 'tables.read'),
    ('OWNER', 'tables.manage'),
    ('OWNER', 'orders.read'),
    ('OWNER', 'orders.create'),
    ('OWNER', 'orders.serve'),
    ('OWNER', 'orders.cancel'),
    ('OWNER', 'kitchen.read'),
    ('OWNER', 'kitchen.update'),
    ('OWNER', 'billing.read'),
    ('OWNER', 'billing.manage'),
    ('OWNER', 'inventory.read'),
    ('OWNER', 'inventory.manage'),
    ('OWNER', 'reports.read'),

    -- MANAGER
    ('MANAGER', 'employees.read'),
    ('MANAGER', 'employees.manage'),
    ('MANAGER', 'menu.read'),
    ('MANAGER', 'menu.manage'),
    ('MANAGER', 'tables.read'),
    ('MANAGER', 'tables.manage'),
    ('MANAGER', 'orders.read'),
    ('MANAGER', 'orders.create'),
    ('MANAGER', 'orders.serve'),
    ('MANAGER', 'orders.cancel'),
    ('MANAGER', 'kitchen.read'),
    ('MANAGER', 'billing.read'),
    ('MANAGER', 'inventory.read'),
    ('MANAGER', 'reports.read'),

    -- WAITER
    ('WAITER', 'menu.read'),
    ('WAITER', 'tables.read'),
    ('WAITER', 'tables.manage'),
    ('WAITER', 'orders.read'),
    ('WAITER', 'orders.create'),
    ('WAITER', 'orders.serve'),

    -- CHEF
    ('CHEF', 'menu.read'),
    ('CHEF', 'kitchen.read'),
    ('CHEF', 'kitchen.update'),

    -- CASHIER
    ('CASHIER', 'menu.read'),
    ('CASHIER', 'tables.read'),
    ('CASHIER', 'orders.read'),
    ('CASHIER', 'orders.create'),
    ('CASHIER', 'billing.read'),
    ('CASHIER', 'billing.manage'),

    -- INVENTORY_MANAGER
    ('INVENTORY_MANAGER', 'menu.read'),
    ('INVENTORY_MANAGER', 'inventory.read'),
    ('INVENTORY_MANAGER', 'inventory.manage');

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('005', 'Seed FREE/PRO subscription plans and RBAC role/permission matrix');
