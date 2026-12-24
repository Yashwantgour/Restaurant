-- ALTER TABLE commits separately. Skip the DDL if a previous execution reached it.
SET @invoice_currency_ddl = IF(
    EXISTS (SELECT 1 FROM information_schema.columns
            WHERE table_schema = DATABASE() AND table_name = 'invoices' AND column_name = 'currency'),
    'DO 0',
    'ALTER TABLE invoices ADD COLUMN currency CHAR(3) CHARACTER SET ascii COLLATE ascii_bin NULL DEFAULT NULL'
);
PREPARE invoice_currency_ddl FROM @invoice_currency_ddl;
EXECUTE invoice_currency_ddl;
DEALLOCATE PREPARE invoice_currency_ddl;

START TRANSACTION;

-- Use only captured or refunded payments linked to the same tenant, order and invoice.
-- Pending-only, absent, malformed and disagreeing currency evidence stays unknown.
UPDATE invoices i
JOIN (
    SELECT restaurant_id, order_id, invoice_id, MIN(currency) AS currency
    FROM payments
    WHERE invoice_id IS NOT NULL AND status IN ('SUCCEEDED', 'REFUNDED')
    GROUP BY restaurant_id, order_id, invoice_id
    HAVING COUNT(DISTINCT CAST(currency AS BINARY)) = 1
       AND COUNT(*) = SUM(REGEXP_LIKE(currency, '^[A-Z]{3}$', 'c'))
) p ON p.restaurant_id = i.restaurant_id AND p.order_id = i.order_id AND p.invoice_id = i.invoice_id
SET i.currency = p.currency
WHERE i.currency IS NULL
  AND NOT EXISTS (SELECT 1 FROM schema_migrations WHERE version = '007');

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('007', 'Snapshot invoice currency and backfill from unambiguous captured payments');

COMMIT;
