-- Migration 003: Orders, Order History, Kitchen Display Tickets, Invoices, and Payments
-- Monetary amounts strictly use DECIMAL(12,2). Cross-tenant references are prevented via composite FKs.

SET NAMES utf8mb4;
SET time_zone = '+00:00';

CREATE TABLE IF NOT EXISTS orders (
    order_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    customer_id BIGINT UNSIGNED NULL,
    table_id BIGINT UNSIGNED NULL,
    session_id BIGINT UNSIGNED NULL,
    order_number VARCHAR(40) NOT NULL,
    order_source ENUM('QR_CUSTOMER', 'WAITER_POS', 'CASHIER_POS') NOT NULL,
    status ENUM('PLACED', 'ACCEPTED', 'PREPARING', 'READY', 'SERVED', 'COMPLETED', 'CANCELLED') NOT NULL DEFAULT 'PLACED',
    payment_status ENUM('UNPAID', 'PARTIAL', 'PAID', 'REFUNDED') NOT NULL DEFAULT 'UNPAID',
    subtotal DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    tax_amount DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    discount_amount DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    total_amount DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    notes VARCHAR(500) NULL,
    created_by_user_id BIGINT UNSIGNED NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (order_id),
    UNIQUE KEY uq_orders_tenant_id (restaurant_id, order_id),
    UNIQUE KEY uq_orders_tenant_number (restaurant_id, order_number),
    KEY idx_orders_tenant_created (restaurant_id, created_at),
    KEY idx_orders_tenant_status (restaurant_id, status),
    CONSTRAINT chk_orders_amounts CHECK (subtotal >= 0 AND tax_amount >= 0 AND discount_amount >= 0 AND total_amount >= 0),
    CONSTRAINT fk_orders_restaurant
        FOREIGN KEY (restaurant_id) REFERENCES restaurants (restaurant_id) ON DELETE RESTRICT,
    CONSTRAINT fk_orders_customer
        FOREIGN KEY (restaurant_id, customer_id) REFERENCES customers (restaurant_id, customer_id) ON DELETE RESTRICT,
    CONSTRAINT fk_orders_table
        FOREIGN KEY (restaurant_id, table_id) REFERENCES restaurant_tables (restaurant_id, table_id) ON DELETE RESTRICT,
    CONSTRAINT fk_orders_session
        FOREIGN KEY (restaurant_id, session_id) REFERENCES dining_sessions (restaurant_id, session_id) ON DELETE RESTRICT,
    CONSTRAINT fk_orders_created_by
        FOREIGN KEY (created_by_user_id) REFERENCES users (user_id) ON DELETE SET NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS order_items (
    order_item_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_id BIGINT UNSIGNED NOT NULL,
    item_id BIGINT UNSIGNED NOT NULL,
    variant_id BIGINT UNSIGNED NULL,
    item_name_snapshot VARCHAR(160) NOT NULL,
    variant_name_snapshot VARCHAR(100) NULL,
    unit_price_snapshot DECIMAL(12,2) NOT NULL,
    quantity INT UNSIGNED NOT NULL,
    line_total DECIMAL(12,2) NOT NULL,
    notes VARCHAR(300) NULL,
    PRIMARY KEY (order_item_id),
    UNIQUE KEY uq_order_items_tenant_id (restaurant_id, order_item_id),
    KEY idx_order_items_tenant_order (restaurant_id, order_id),
    CONSTRAINT chk_order_items_qty CHECK (quantity > 0),
    CONSTRAINT chk_order_items_amounts CHECK (unit_price_snapshot >= 0 AND line_total >= 0),
    CONSTRAINT fk_order_items_order
        FOREIGN KEY (restaurant_id, order_id) REFERENCES orders (restaurant_id, order_id) ON DELETE RESTRICT,
    CONSTRAINT fk_order_items_item
        FOREIGN KEY (restaurant_id, item_id) REFERENCES menu_items (restaurant_id, item_id) ON DELETE RESTRICT,
    CONSTRAINT fk_order_items_variant
        FOREIGN KEY (restaurant_id, variant_id) REFERENCES item_variants (restaurant_id, variant_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS order_item_addons (
    order_item_addon_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_item_id BIGINT UNSIGNED NOT NULL,
    addon_id BIGINT UNSIGNED NULL,
    addon_name_snapshot VARCHAR(100) NOT NULL,
    price_snapshot DECIMAL(12,2) NOT NULL,
    PRIMARY KEY (order_item_addon_id),
    KEY idx_order_item_addons_item (restaurant_id, order_item_id),
    CONSTRAINT fk_order_item_addons_order_item
        FOREIGN KEY (restaurant_id, order_item_id) REFERENCES order_items (restaurant_id, order_item_id) ON DELETE RESTRICT,
    CONSTRAINT fk_order_item_addons_addon
        FOREIGN KEY (restaurant_id, addon_id) REFERENCES add_ons (restaurant_id, addon_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS order_status_history (
    history_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_id BIGINT UNSIGNED NOT NULL,
    old_status VARCHAR(32) NULL,
    new_status VARCHAR(32) NOT NULL,
    changed_by_user_id BIGINT UNSIGNED NULL,
    reason VARCHAR(255) NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (history_id),
    KEY idx_order_status_history_order (restaurant_id, order_id, created_at),
    CONSTRAINT fk_order_status_history_order
        FOREIGN KEY (restaurant_id, order_id) REFERENCES orders (restaurant_id, order_id) ON DELETE RESTRICT,
    CONSTRAINT fk_order_status_history_user
        FOREIGN KEY (changed_by_user_id) REFERENCES users (user_id) ON DELETE SET NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS kitchen_tickets (
    ticket_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_id BIGINT UNSIGNED NOT NULL,
    status ENUM('PENDING', 'ACCEPTED', 'PREPARING', 'READY', 'CANCELLED') NOT NULL DEFAULT 'PENDING',
    priority TINYINT NOT NULL DEFAULT 0,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    started_at DATETIME(3) NULL,
    ready_at DATETIME(3) NULL,
    PRIMARY KEY (ticket_id),
    UNIQUE KEY uq_kitchen_tickets_tenant_id (restaurant_id, ticket_id),
    UNIQUE KEY uq_kitchen_tickets_tenant_order (restaurant_id, order_id),
    KEY idx_kitchen_tickets_tenant_status (restaurant_id, status, created_at),
    CONSTRAINT fk_kitchen_tickets_order
        FOREIGN KEY (restaurant_id, order_id) REFERENCES orders (restaurant_id, order_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS kitchen_ticket_items (
    ticket_item_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    ticket_id BIGINT UNSIGNED NOT NULL,
    order_item_id BIGINT UNSIGNED NOT NULL,
    quantity INT UNSIGNED NOT NULL,
    status ENUM('PENDING', 'PREPARING', 'READY', 'CANCELLED') NOT NULL DEFAULT 'PENDING',
    notes VARCHAR(300) NULL,
    PRIMARY KEY (ticket_item_id),
    KEY idx_kitchen_ticket_items_ticket (restaurant_id, ticket_id),
    CONSTRAINT fk_kitchen_ticket_items_ticket
        FOREIGN KEY (restaurant_id, ticket_id) REFERENCES kitchen_tickets (restaurant_id, ticket_id) ON DELETE CASCADE,
    CONSTRAINT fk_kitchen_ticket_items_order_item
        FOREIGN KEY (restaurant_id, order_item_id) REFERENCES order_items (restaurant_id, order_item_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS invoices (
    invoice_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_id BIGINT UNSIGNED NOT NULL,
    invoice_number VARCHAR(50) NOT NULL,
    subtotal DECIMAL(12,2) NOT NULL,
    tax_amount DECIMAL(12,2) NOT NULL,
    discount_amount DECIMAL(12,2) NOT NULL,
    total_amount DECIMAL(12,2) NOT NULL,
    status ENUM('ISSUED', 'PAID', 'VOID') NOT NULL DEFAULT 'ISSUED',
    issued_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (invoice_id),
    UNIQUE KEY uq_invoices_tenant_id (restaurant_id, invoice_id),
    UNIQUE KEY uq_invoices_tenant_order (restaurant_id, order_id),
    UNIQUE KEY uq_invoices_tenant_number (restaurant_id, invoice_number),
    CONSTRAINT chk_invoices_amounts CHECK (subtotal >= 0 AND tax_amount >= 0 AND discount_amount >= 0 AND total_amount >= 0),
    CONSTRAINT fk_invoices_order
        FOREIGN KEY (restaurant_id, order_id) REFERENCES orders (restaurant_id, order_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS payments (
    payment_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_id BIGINT UNSIGNED NOT NULL,
    invoice_id BIGINT UNSIGNED NULL,
    method ENUM('CASH', 'CARD', 'UPI', 'ONLINE') NOT NULL DEFAULT 'CASH',
    provider VARCHAR(50) NOT NULL DEFAULT 'MANUAL',
    provider_order_id VARCHAR(120) NULL,
    provider_payment_id VARCHAR(120) NULL,
    amount DECIMAL(12,2) NOT NULL,
    currency CHAR(3) NOT NULL DEFAULT 'INR',
    status ENUM('PENDING', 'SUCCEEDED', 'FAILED', 'REFUNDED') NOT NULL DEFAULT 'PENDING',
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (payment_id),
    UNIQUE KEY uq_payments_tenant_id (restaurant_id, payment_id),
    KEY idx_payments_tenant_order (restaurant_id, order_id),
    KEY idx_payments_provider_ids (provider, provider_payment_id),
    CONSTRAINT chk_payments_amount CHECK (amount > 0),
    CONSTRAINT fk_payments_order
        FOREIGN KEY (restaurant_id, order_id) REFERENCES orders (restaurant_id, order_id) ON DELETE RESTRICT,
    CONSTRAINT fk_payments_invoice
        FOREIGN KEY (restaurant_id, invoice_id) REFERENCES invoices (restaurant_id, invoice_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS payment_events (
    event_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    payment_id BIGINT UNSIGNED NOT NULL,
    provider_event_id VARCHAR(150) NOT NULL,
    event_type VARCHAR(80) NOT NULL,
    payload_json JSON NULL,
    processed_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (event_id),
    UNIQUE KEY uq_payment_events_provider_event (provider_event_id),
    KEY idx_payment_events_payment (restaurant_id, payment_id),
    CONSTRAINT fk_payment_events_payment
        FOREIGN KEY (restaurant_id, payment_id) REFERENCES payments (restaurant_id, payment_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('003', 'Orders, order status history, kitchen tickets, invoices, and payments');
