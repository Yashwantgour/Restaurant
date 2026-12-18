# Database Schema

Database: MySQL 8 with InnoDB. This is the logical schema baseline;
finalize exact SQL types and migration order during implementation.

## Identity and tenant tables

### users

`user_id` PK, `name`, `email` UNIQUE, `phone`, `password_hash`,
`email_verified_at`, `status`, `created_at`, `updated_at`.

### restaurants

`restaurant_id` PK, `restaurant_name`, `slug` UNIQUE, `restaurant_type`,
`address`, `phone`, `logo_url`, `timezone`, `status`, timestamps.

### restaurant_members

`member_id` PK, `restaurant_id` FK, `user_id` FK, `role`, `status`,
`created_at`; unique `(restaurant_id,user_id)`.

### platform_roles

`user_id`, `role`, `created_at`. Keep Super Admin separate from
restaurant roles.

## Plans

### plans

`plan_id` PK, `plan_name`, `price`, `max_employees`, `max_tables`,
`features_json`, `is_active`.

### subscriptions

`subscription_id` PK, `restaurant_id` FK, `plan_id` FK, `status`,
`start_date`, `end_date`, `created_at`.

## Restaurant operations

-   `restaurant_settings(restaurant_id, setting_key, setting_value, updated_at)`
-   `restaurant_tables(table_id, restaurant_id, table_name, capacity, status, qr_token_hash, created_at)`;
    unique `(restaurant_id,table_name)`.
-   `dining_sessions(session_id, restaurant_id, table_id, session_token_hash, status, opened_at, closed_at)`
-   `menu_categories(category_id, restaurant_id, name, display_order, is_active)`
-   `menu_items(item_id, restaurant_id, category_id, name, description, price, image_url, availability_status, dietary_label, created_at, updated_at)`
-   `item_variants(variant_id, restaurant_id, item_id, name, price_delta, is_active)`
-   `add_ons(addon_id, restaurant_id, name, price, is_active)`
-   `item_addons(restaurant_id, item_id, addon_id)`
-   `customers(customer_id, restaurant_id, name, phone, created_at)`

## Orders

### orders

`order_id` PK, `restaurant_id`, `customer_id` nullable, `table_id`
nullable, `session_id` nullable, `order_number`, `order_source`,
`status`, `subtotal`, `tax_amount`, `discount_amount`, `total_amount`,
`created_by_user_id`, timestamps. Unique `(restaurant_id,order_number)`.
Index `(restaurant_id,created_at)` and `(restaurant_id,status)`.

### order_items

`order_item_id`, `restaurant_id`, `order_id`, `item_id`,
`item_name_snapshot`, `unit_price_snapshot`, `quantity`, `line_total`,
`notes`.

### order_item_addons

`order_item_addon_id`, `restaurant_id`, `order_item_id`,
`addon_name_snapshot`, `price_snapshot`.

### order_status_history

`history_id`, `restaurant_id`, `order_id`, `old_status`, `new_status`,
`changed_by_user_id`, `created_at`.

## Kitchen

-   `kitchen_tickets(ticket_id, restaurant_id, order_id, status, priority, created_at, started_at, ready_at)`
-   `kitchen_ticket_items(ticket_item_id, restaurant_id, ticket_id, order_item_id, quantity, status, notes)`

## Billing and payments

-   `invoices(invoice_id, restaurant_id, order_id, invoice_number, subtotal, tax_amount, discount_amount, total_amount, issued_at)`
-   `payments(payment_id, restaurant_id, order_id, provider, provider_order_id, provider_payment_id, amount, currency, status, created_at, updated_at)`
-   `payment_events(event_id, restaurant_id, payment_id, provider_event_id, event_type, processed_at)`

## Inventory

-   `ingredients(ingredient_id, restaurant_id, name, unit, current_quantity, low_stock_threshold, is_active)`
-   `recipes(recipe_id, restaurant_id, menu_item_id, ingredient_id, quantity_required)`
-   `inventory_transactions(transaction_id, restaurant_id, ingredient_id, transaction_type, quantity_delta, reference_type, reference_id, created_by_user_id, created_at)`
-   `suppliers(supplier_id, restaurant_id, name, phone, address)`
-   `purchase_orders(purchase_order_id, restaurant_id, supplier_id, status, total_amount, created_at)`
-   `purchase_order_items(purchase_order_item_id, restaurant_id, purchase_order_id, ingredient_id, quantity, unit_cost)`

## Reliability and audit

-   `refresh_tokens(token_id, user_id, token_hash, expires_at, revoked_at, created_at)`
-   `email_verification_tokens(token_id, user_id, token_hash, expires_at, used_at)`
-   `password_reset_tokens(token_id, user_id, token_hash, expires_at, used_at)`
-   `audit_logs(audit_id, restaurant_id nullable, actor_user_id, action, entity_type, entity_id, metadata_json, created_at)`
-   `idempotency_keys(id, scope, idempotency_key, request_hash, response_json, created_at)`;
    unique `(scope,idempotency_key)`.

## Relationships

``` text
users 1—N restaurant_members N—1 restaurants
restaurants 1—N menu_items
restaurants 1—N restaurant_tables
restaurants 1—N orders
orders 1—N order_items
orders 1—N kitchen_tickets
orders 1—N payments
menu_items 1—N recipes
ingredients 1—N inventory_transactions
```

## Tenant integrity

Include `restaurant_id` on tenant-owned tables. Prefer composite foreign
keys containing `restaurant_id` to prevent cross-tenant references. Use
tenant-scoped unique constraints and indexes. Every tenant repository
query must receive trusted tenant context.

## Inventory concurrency example

``` sql
UPDATE ingredients
SET current_quantity = current_quantity - ?
WHERE restaurant_id = ?
  AND ingredient_id = ?
  AND current_quantity >= ?;
```

Check affected rows and write the inventory transaction in the same
database transaction.
