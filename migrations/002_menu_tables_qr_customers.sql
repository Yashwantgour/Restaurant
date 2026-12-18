-- Migration 002: Tables, QR Dining Sessions, Menu Catalog, and Customers
-- Uses composite (restaurant_id, entity_id) foreign keys to enforce strict tenant isolation.

SET NAMES utf8mb4;
SET time_zone = '+00:00';

CREATE TABLE IF NOT EXISTS restaurant_tables (
    table_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    table_name VARCHAR(60) NOT NULL,
    capacity INT UNSIGNED NOT NULL DEFAULT 2,
    status ENUM('AVAILABLE', 'OCCUPIED', 'RESERVED', 'INACTIVE') NOT NULL DEFAULT 'AVAILABLE',
    qr_token_hash CHAR(64) NULL,
    qr_rotated_at DATETIME(3) NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (table_id),
    UNIQUE KEY uq_restaurant_tables_tenant_name (restaurant_id, table_name),
    UNIQUE KEY uq_restaurant_tables_tenant_id (restaurant_id, table_id),
    UNIQUE KEY uq_restaurant_tables_qr_hash (qr_token_hash),
    CONSTRAINT fk_restaurant_tables_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS dining_sessions (
    session_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    table_id BIGINT UNSIGNED NOT NULL,
    session_token_hash CHAR(64) NOT NULL,
    status ENUM('OPEN', 'CLOSED', 'EXPIRED') NOT NULL DEFAULT 'OPEN',
    opened_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    closed_at DATETIME(3) NULL,
    PRIMARY KEY (session_id),
    UNIQUE KEY uq_dining_sessions_token_hash (session_token_hash),
    UNIQUE KEY uq_dining_sessions_tenant_id (restaurant_id, session_id),
    KEY idx_dining_sessions_tenant_table (restaurant_id, table_id, status),
    CONSTRAINT fk_dining_sessions_table
        FOREIGN KEY (restaurant_id, table_id) REFERENCES restaurant_tables (restaurant_id, table_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS menu_categories (
    category_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    name VARCHAR(120) NOT NULL,
    display_order INT NOT NULL DEFAULT 0,
    is_active TINYINT(1) NOT NULL DEFAULT 1,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (category_id),
    UNIQUE KEY uq_menu_categories_tenant_name (restaurant_id, name),
    UNIQUE KEY uq_menu_categories_tenant_id (restaurant_id, category_id),
    KEY idx_menu_categories_order (restaurant_id, display_order),
    CONSTRAINT fk_menu_categories_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS menu_items (
    item_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    category_id BIGINT UNSIGNED NOT NULL,
    name VARCHAR(160) NOT NULL,
    description TEXT NULL,
    price DECIMAL(12,2) NOT NULL,
    image_url VARCHAR(500) NULL,
    availability_status ENUM('AVAILABLE', 'UNAVAILABLE', 'OUT_OF_STOCK') NOT NULL DEFAULT 'AVAILABLE',
    dietary_label ENUM('VEG', 'NON_VEG', 'VEGAN', 'EGG', 'OTHER') NOT NULL DEFAULT 'VEG',
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (item_id),
    UNIQUE KEY uq_menu_items_tenant_id (restaurant_id, item_id),
    KEY idx_menu_items_tenant_category (restaurant_id, category_id),
    KEY idx_menu_items_tenant_avail (restaurant_id, availability_status),
    CONSTRAINT chk_menu_items_price CHECK (price >= 0),
    CONSTRAINT fk_menu_items_category
        FOREIGN KEY (restaurant_id, category_id) REFERENCES menu_categories (restaurant_id, category_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS item_variants (
    variant_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    item_id BIGINT UNSIGNED NOT NULL,
    name VARCHAR(100) NOT NULL,
    price_delta DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    is_active TINYINT(1) NOT NULL DEFAULT 1,
    PRIMARY KEY (variant_id),
    UNIQUE KEY uq_item_variants_tenant_id (restaurant_id, variant_id),
    UNIQUE KEY uq_item_variants_item_name (restaurant_id, item_id, name),
    CONSTRAINT fk_item_variants_item
        FOREIGN KEY (restaurant_id, item_id) REFERENCES menu_items (restaurant_id, item_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS add_ons (
    addon_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    name VARCHAR(100) NOT NULL,
    price DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    is_active TINYINT(1) NOT NULL DEFAULT 1,
    PRIMARY KEY (addon_id),
    UNIQUE KEY uq_add_ons_tenant_id (restaurant_id, addon_id),
    UNIQUE KEY uq_add_ons_tenant_name (restaurant_id, name),
    CONSTRAINT chk_add_ons_price CHECK (price >= 0),
    CONSTRAINT fk_add_ons_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS item_addons (
    restaurant_id BIGINT UNSIGNED NOT NULL,
    item_id BIGINT UNSIGNED NOT NULL,
    addon_id BIGINT UNSIGNED NOT NULL,
    PRIMARY KEY (restaurant_id, item_id, addon_id),
    CONSTRAINT fk_item_addons_item
        FOREIGN KEY (restaurant_id, item_id) REFERENCES menu_items (restaurant_id, item_id) ON DELETE CASCADE,
    CONSTRAINT fk_item_addons_addon
        FOREIGN KEY (restaurant_id, addon_id) REFERENCES add_ons (restaurant_id, addon_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS customers (
    customer_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    name VARCHAR(150) NOT NULL,
    phone VARCHAR(32) NULL,
    email VARCHAR(255) NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (customer_id),
    UNIQUE KEY uq_customers_tenant_id (restaurant_id, customer_id),
    KEY idx_customers_tenant_phone (restaurant_id, phone),
    CONSTRAINT fk_customers_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('002', 'Tables, QR dining sessions, menu catalog, and customers');
