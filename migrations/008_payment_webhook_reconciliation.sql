-- Run with billing writers paused. The first ALTER is atomic; the three DDL steps commit separately.
SET @provider_event_ddl = IF(
    EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = DATABASE()
            AND table_name = 'payment_events' AND column_name = 'provider_account_id'),
    'DO 0',
    'ALTER TABLE payment_events
        ADD COLUMN provider VARBINARY(50) NULL,
        ADD COLUMN provider_account_id VARBINARY(120) NULL,
        ADD COLUMN payload_sha256 CHAR(64) CHARACTER SET ascii COLLATE ascii_bin NULL,
        ADD COLUMN processing_status VARCHAR(32) CHARACTER SET ascii COLLATE ascii_bin NOT NULL DEFAULT ''LEGACY'',
        ADD COLUMN event_key VARBINARY(600) GENERATED ALWAYS AS (CAST(provider_event_id AS BINARY)) VIRTUAL,
        ADD COLUMN local_event_key VARBINARY(600) GENERATED ALWAYS AS (IF(provider IS NULL, event_key, NULL)) VIRTUAL,
        DROP INDEX uq_payment_events_provider_event,
        ADD UNIQUE KEY uq_payment_event_scope (provider, provider_account_id, event_key),
        ADD UNIQUE KEY uq_payment_event_local (local_event_key),
        ADD UNIQUE KEY uq_payment_event_tenant_reference (restaurant_id, payment_id, event_id)'
);
PREPARE provider_event_ddl FROM @provider_event_ddl;
EXECUTE provider_event_ddl;
DEALLOCATE PREPARE provider_event_ddl;

CREATE TABLE IF NOT EXISTS payment_event_security_conflicts (
    event_id BIGINT UNSIGNED NOT NULL,
    submitted_restaurant_id BIGINT UNSIGNED NOT NULL,
    submitted_payment_id BIGINT UNSIGNED NOT NULL,
    submitted_payload_sha256 CHAR(64) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (event_id, submitted_payload_sha256),
    CONSTRAINT fk_payment_security_event FOREIGN KEY (event_id) REFERENCES payment_events (event_id),
    CONSTRAINT fk_payment_security_payment FOREIGN KEY (submitted_restaurant_id, submitted_payment_id)
        REFERENCES payments (restaurant_id, payment_id)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS payment_reconciliations (
    reconciliation_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_id BIGINT UNSIGNED NOT NULL,
    payment_id BIGINT UNSIGNED NOT NULL,
    provider VARBINARY(50) NOT NULL,
    provider_account_id VARBINARY(120) NOT NULL,
    provider_payment_id VARBINARY(120) NOT NULL,
    capture_event_id BIGINT UNSIGNED NULL,
    refund_event_id BIGINT UNSIGNED NULL,
    reason VARCHAR(48) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
    amount DECIMAL(12,2) NOT NULL,
    currency CHAR(3) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
    status ENUM('PENDING', 'SETTLED', 'REQUIRES_COMPENSATION', 'COMPENSATION_PENDING', 'RESOLVED', 'MANUAL_REVIEW') NOT NULL,
    last_error_code VARCHAR(48) CHARACTER SET ascii COLLATE ascii_bin NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
    PRIMARY KEY (reconciliation_id),
    UNIQUE KEY uq_reconcile_provider_capture (provider, provider_account_id, provider_payment_id),
    KEY idx_reconcile_work (restaurant_id, status, created_at),
    CONSTRAINT chk_reconcile_amount CHECK (amount > 0),
    CONSTRAINT fk_reconcile_order FOREIGN KEY (restaurant_id, order_id) REFERENCES orders (restaurant_id, order_id),
    CONSTRAINT fk_reconcile_payment FOREIGN KEY (restaurant_id, payment_id) REFERENCES payments (restaurant_id, payment_id),
    CONSTRAINT fk_reconcile_capture_event FOREIGN KEY (restaurant_id, payment_id, capture_event_id)
        REFERENCES payment_events (restaurant_id, payment_id, event_id),
    CONSTRAINT fk_reconcile_refund_event FOREIGN KEY (restaurant_id, payment_id, refund_event_id)
        REFERENCES payment_events (restaurant_id, payment_id, event_id)
) ENGINE=InnoDB;

START TRANSACTION;

-- Scope only historical evidence that matches its payment binding. Original raw bytes are unavailable.
UPDATE payment_events e JOIN payments p ON p.restaurant_id = e.restaurant_id AND p.payment_id = e.payment_id
SET e.provider = p.provider, e.provider_account_id = p.provider_account_id
WHERE e.provider IS NULL AND e.processing_status = 'LEGACY' AND p.method = 'ONLINE'
  AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.eventId')) = BINARY e.provider_event_id
  AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.provider')) = BINARY p.provider
  AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.providerAccountId')) = BINARY p.provider_account_id
  AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.providerOrderId')) = BINARY p.provider_order_id
  AND NOT EXISTS (SELECT 1 FROM schema_migrations WHERE version = '008');

-- Queue historical losing captures and seed the capture registry from previously accepted evidence.
INSERT INTO payment_reconciliations (restaurant_id, order_id, payment_id, provider, provider_account_id,
    provider_payment_id, capture_event_id, refund_event_id, reason, amount, currency, status, last_error_code)
WITH captures AS (
    SELECT p.restaurant_id, p.order_id, p.payment_id, e.provider, e.provider_account_id,
        CAST(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.providerPaymentId')) AS BINARY) AS capture_ref,
        e.event_id, p.amount, p.currency, p.status AS payment_status,
        BINARY p.provider_payment_id = BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.providerPaymentId'))
            AND e.event_type <> 'payment.capture_conflict' AS is_winner
    FROM payment_events e JOIN payments p ON p.restaurant_id = e.restaurant_id AND p.payment_id = e.payment_id
    WHERE e.provider IS NOT NULL AND e.processing_status = 'LEGACY'
      AND e.event_type IN ('payment.capture_conflict', 'payment.captured', 'payment.succeeded')
      AND REGEXP_LIKE(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.providerPaymentId')), '^[A-Za-z0-9_.-]{1,120}$', 'c')
      AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json, '$.currency')) = BINARY p.currency
      AND NOT EXISTS (SELECT 1 FROM schema_migrations WHERE version = '008')
), ranked AS (
    SELECT captures.*,
        ROW_NUMBER() OVER (PARTITION BY provider, provider_account_id, capture_ref
                           ORDER BY COALESCE(is_winner, 0) DESC, event_id) AS position_in_capture,
        MIN(payment_id) OVER (PARTITION BY provider, provider_account_id, capture_ref) AS first_payment,
        MAX(payment_id) OVER (PARTITION BY provider, provider_account_id, capture_ref) AS last_payment
    FROM captures
), linked AS (
    SELECT ranked.*, (SELECT MIN(r.event_id) FROM payment_events r
        WHERE r.restaurant_id = ranked.restaurant_id AND r.payment_id = ranked.payment_id
          AND r.event_type IN ('payment.refunded', 'refund.processed')
          AND r.provider = ranked.provider AND r.provider_account_id = ranked.provider_account_id
          AND BINARY JSON_UNQUOTE(JSON_EXTRACT(r.payload_json, '$.providerPaymentId')) = ranked.capture_ref
          AND BINARY JSON_UNQUOTE(JSON_EXTRACT(r.payload_json, '$.currency')) = BINARY ranked.currency) AS refund_id
    FROM ranked WHERE position_in_capture = 1
)
SELECT restaurant_id, order_id, payment_id, provider, provider_account_id, capture_ref, event_id, refund_id,
    CASE WHEN first_payment <> last_payment THEN 'HISTORICAL_BINDING_CONFLICT'
         WHEN is_winner THEN 'ORDER_SETTLEMENT' ELSE 'HISTORICAL_LOSING_CAPTURE' END,
    amount, currency,
    CASE WHEN first_payment <> last_payment OR (is_winner AND payment_status = 'REFUNDED' AND refund_id IS NULL)
         THEN 'MANUAL_REVIEW' WHEN is_winner AND refund_id IS NOT NULL THEN 'RESOLVED'
         WHEN is_winner THEN 'SETTLED' ELSE 'REQUIRES_COMPENSATION' END,
    CASE WHEN first_payment <> last_payment THEN 'CAPTURE_BINDING_CONFLICT'
         WHEN is_winner AND payment_status = 'REFUNDED' AND refund_id IS NULL THEN 'REFUND_EVIDENCE_MISSING' END
FROM linked;

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('008', 'Scope provider webhook identity and track capture and refund reconciliation');

COMMIT;
