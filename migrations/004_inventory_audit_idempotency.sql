-- Migration 004: Inventory, Recipes, Suppliers, Purchase Orders, Audit Logs, and Idempotency
-- Includes CHECK (current_quantity >= 0) to guarantee non-negative stock alongside atomic conditional SQL updates.

SET NAMES utf8mb4;
SET time_zone = '+00:00';

CREATE TABLE IF NOT EXISTS ingredients (
    ingredient_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    name VARCHAR(150) NOT NULL,
    category VARCHAR(80) NULL,
    unit VARCHAR(32) NOT NULL,
    current_quantity DECIMAL(12,3) NOT NULL DEFAULT 0.000,
    low_stock_threshold DECIMAL(12,3) NOT NULL DEFAULT 0.000,
    is_active TINYINT(1) NOT NULL DEFAULT 1,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (ingredient_id),
    UNIQUE KEY uq_ingredients_tenant_id (restaurant_id, ingredient_id),
    UNIQUE KEY uq_ingredients_tenant_name (restaurant_id, name),
    CONSTRAINT chk_ingredients_non_negative CHECK (current_quantity >= 0),
    CONSTRAINT fk_ingredients_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS recipes (
    recipe_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    menu_item_id BIGINT UNSIGNED NOT NULL,
    ingredient_id BIGINT UNSIGNED NOT NULL,
    quantity_required DECIMAL(12,3) NOT NULL,
    PRIMARY KEY (recipe_id),
    UNIQUE KEY uq_recipes_item_ingredient (restaurant_id, menu_item_id, ingredient_id),
    CONSTRAINT chk_recipes_positive_qty CHECK (quantity_required > 0),
    CONSTRAINT fk_recipes_menu_item
        FOREIGN KEY (restaurant_id, menu_item_id) REFERENCES menu_items (restaurant_id, item_id) ON DELETE CASCADE,
    CONSTRAINT fk_recipes_ingredient
        FOREIGN KEY (restaurant_id, ingredient_id) REFERENCES ingredients (restaurant_id, ingredient_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS inventory_transactions (
    transaction_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    ingredient_id BIGINT UNSIGNED NOT NULL,
    transaction_type ENUM('PURCHASE', 'ORDER_DEDUCTION', 'WASTAGE', 'ADJUSTMENT') NOT NULL,
    quantity_delta DECIMAL(12,3) NOT NULL,
    reference_type VARCHAR(50) NULL,
    reference_id BIGINT UNSIGNED NULL,
    notes VARCHAR(255) NULL,
    created_by_user_id BIGINT UNSIGNED NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (transaction_id),
    KEY idx_inventory_tx_tenant_ing (restaurant_id, ingredient_id, created_at),
    KEY idx_inventory_tx_ref (restaurant_id, reference_type, reference_id),
    CONSTRAINT fk_inventory_tx_ingredient
        FOREIGN KEY (restaurant_id, ingredient_id) REFERENCES ingredients (restaurant_id, ingredient_id) ON DELETE RESTRICT,
    CONSTRAINT fk_inventory_tx_user
        FOREIGN KEY (created_by_user_id) REFERENCES users (user_id) ON DELETE SET NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS suppliers (
    supplier_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    name VARCHAR(150) NOT NULL,
    phone VARCHAR(32) NULL,
    email VARCHAR(255) NULL,
    address VARCHAR(400) NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (supplier_id),
    UNIQUE KEY uq_suppliers_tenant_id (restaurant_id, supplier_id),
    CONSTRAINT fk_suppliers_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS purchase_orders (
    purchase_order_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    supplier_id BIGINT UNSIGNED NOT NULL,
    status ENUM('DRAFT', 'ORDERED', 'RECEIVED', 'CANCELLED') NOT NULL DEFAULT 'DRAFT',
    total_amount DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    received_at DATETIME(3) NULL,
    PRIMARY KEY (purchase_order_id),
    UNIQUE KEY uq_purchase_orders_tenant_id (restaurant_id, purchase_order_id),
    KEY idx_purchase_orders_tenant_status (restaurant_id, status),
    CONSTRAINT fk_purchase_orders_supplier
        FOREIGN KEY (restaurant_id, supplier_id) REFERENCES suppliers (restaurant_id, supplier_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS purchase_order_items (
    purchase_order_item_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    purchase_order_id BIGINT UNSIGNED NOT NULL,
    ingredient_id BIGINT UNSIGNED NOT NULL,
    quantity DECIMAL(12,3) NOT NULL,
    unit_cost DECIMAL(12,2) NOT NULL,
    PRIMARY KEY (purchase_order_item_id),
    KEY idx_purchase_order_items_po (restaurant_id, purchase_order_id),
    CONSTRAINT chk_purchase_order_items_qty CHECK (quantity > 0),
    CONSTRAINT fk_purchase_order_items_po
        FOREIGN KEY (restaurant_id, purchase_order_id) REFERENCES purchase_orders (restaurant_id, purchase_order_id) ON DELETE CASCADE,
    CONSTRAINT fk_purchase_order_items_ingredient
        FOREIGN KEY (restaurant_id, ingredient_id) REFERENCES ingredients (restaurant_id, ingredient_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS audit_logs (
    audit_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NULL,
    actor_user_id BIGINT UNSIGNED NULL,
    action VARCHAR(100) NOT NULL,
    entity_type VARCHAR(80) NOT NULL,
    entity_id VARCHAR(80) NULL,
    metadata_json JSON NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (audit_id),
    KEY idx_audit_logs_tenant_created (restaurant_id, created_at),
    KEY idx_audit_logs_actor (actor_user_id, created_at),
    CONSTRAINT fk_audit_logs_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE SET NULL,
    CONSTRAINT fk_audit_logs_actor
        FOREIGN KEY (actor_user_id) REFERENCES users (user_id) ON DELETE SET NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS idempotency_keys (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    scope VARCHAR(100) NOT NULL,
    idempotency_key VARCHAR(128) NOT NULL,
    request_hash CHAR(64) NOT NULL,
    response_status SMALLINT UNSIGNED NOT NULL,
    response_json JSON NOT NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (id),
    UNIQUE KEY uq_idempotency_scope_key (scope, idempotency_key),
    KEY idx_idempotency_created (created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('004', 'Inventory, recipes, suppliers, purchase orders, audit logs, and idempotency keys');
