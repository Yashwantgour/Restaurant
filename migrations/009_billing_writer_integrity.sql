-- Drain all billing writers before applying. Each ALTER is atomic and independently resumable.
SET @ddl = IF(EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE()
    AND table_name='orders' AND column_name='billing_revision'), 'DO 0',
    'ALTER TABLE orders ADD COLUMN billing_revision BIGINT UNSIGNED NOT NULL DEFAULT 0');
PREPARE billing_ddl FROM @ddl;
EXECUTE billing_ddl;
DEALLOCATE PREPARE billing_ddl;

SET @ddl = IF(EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE()
    AND table_name='invoices' AND column_name='billing_revision'), 'DO 0',
    'ALTER TABLE invoices ADD COLUMN billing_revision BIGINT UNSIGNED NOT NULL DEFAULT 0,
        ADD UNIQUE KEY uq_invoice_order_ref (restaurant_id, order_id, invoice_id)');
PREPARE billing_ddl FROM @ddl;
EXECUTE billing_ddl;
DEALLOCATE PREPARE billing_ddl;

SET @ddl = IF(EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE()
    AND table_name='payments' AND column_name='billing_revision'), 'DO 0',
    'ALTER TABLE payments ADD COLUMN billing_revision BIGINT UNSIGNED NOT NULL DEFAULT 0,
        MODIFY provider VARBINARY(200) NOT NULL DEFAULT ''MANUAL'',
        MODIFY provider_account_id VARBINARY(120) NULL,
        MODIFY provider_order_id VARBINARY(480) NULL,
        MODIFY provider_payment_id VARBINARY(480) NULL,
        ADD UNIQUE KEY uq_payment_order_ref (restaurant_id, order_id, payment_id),
        ADD CONSTRAINT fk_payment_exact_invoice FOREIGN KEY (restaurant_id, order_id, invoice_id)
            REFERENCES invoices (restaurant_id, order_id, invoice_id)');
PREPARE billing_ddl FROM @ddl;
EXECUTE billing_ddl;
DEALLOCATE PREPARE billing_ddl;

SET @ddl = IF(EXISTS(SELECT 1 FROM information_schema.columns WHERE table_schema=DATABASE()
    AND table_name='payment_events' AND column_name='billing_revision'), 'DO 0',
    'ALTER TABLE payment_events ADD COLUMN billing_revision BIGINT UNSIGNED NOT NULL DEFAULT 0');
PREPARE billing_ddl FROM @ddl;
EXECUTE billing_ddl;
DEALLOCATE PREPARE billing_ddl;

CREATE TABLE IF NOT EXISTS billing_order_settlement_claims (
    restaurant_id BIGINT UNSIGNED NOT NULL,
    order_id BIGINT UNSIGNED NOT NULL,
    payment_id BIGINT UNSIGNED NOT NULL,
    historical_conflict BOOLEAN NOT NULL DEFAULT FALSE,
    PRIMARY KEY (restaurant_id, order_id),
    CONSTRAINT fk_settlement_claim_payment FOREIGN KEY (restaurant_id, order_id, payment_id)
        REFERENCES payments (restaurant_id, order_id, payment_id)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS payment_reconciliation_reviews (
    review_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
    event_id BIGINT UNSIGNED NULL,
    provider VARBINARY(50) NOT NULL,
    provider_account_id VARBINARY(120) NOT NULL,
    provider_order_id VARBINARY(120) NOT NULL,
    provider_payment_id VARBINARY(120) NOT NULL,
    provider_event_key VARBINARY(150) NOT NULL,
    payload_sha256 CHAR(64) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
    reported_amount DECIMAL(22,2) NOT NULL,
    reported_currency CHAR(3) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
    reason VARCHAR(48) CHARACTER SET ascii COLLATE ascii_bin NOT NULL,
    created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    UNIQUE KEY uq_provider_review (provider, provider_account_id, provider_event_key, payload_sha256, reason),
    CONSTRAINT fk_review_event FOREIGN KEY (event_id) REFERENCES payment_events (event_id)
) ENGINE=InnoDB;

-- Historical duplicates remain visible. Their order is fenced without picking a refund winner.
INSERT INTO billing_order_settlement_claims (restaurant_id, order_id, payment_id, historical_conflict)
SELECT restaurant_id, order_id, MIN(payment_id), COUNT(*) > 1
FROM payments WHERE status IN ('SUCCEEDED', 'REFUNDED')
    AND NOT EXISTS (SELECT 1 FROM schema_migrations WHERE version='009')
GROUP BY restaurant_id, order_id
ON DUPLICATE KEY UPDATE historical_conflict = billing_order_settlement_claims.historical_conflict;

DELIMITER $$

CREATE TRIGGER IF NOT EXISTS billing009_order_insert BEFORE INSERT ON orders FOR EACH ROW
BEGIN
    IF NEW.payment_status <> 'UNPAID' THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='New orders must be unpaid';
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_order_update BEFORE UPDATE ON orders FOR EACH ROW
BEGIN
    IF NEW.payment_status <> OLD.payment_status OR NEW.total_amount <> OLD.total_amount OR
       NEW.subtotal <> OLD.subtotal OR NEW.tax_amount <> OLD.tax_amount OR NEW.discount_amount <> OLD.discount_amount THEN
        IF NEW.billing_revision <> OLD.billing_revision + 1 THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Order billing writer is incompatible';
        END IF;
        IF NEW.payment_status <> OLD.payment_status AND
           (NEW.payment_status NOT IN ('PAID', 'REFUNDED') OR NOT EXISTS (
                SELECT 1 FROM billing_order_settlement_claims c JOIN payments p ON p.payment_id=c.payment_id
                WHERE c.restaurant_id=OLD.restaurant_id AND c.order_id=OLD.order_id AND NOT c.historical_conflict
                AND p.status=IF(NEW.payment_status='PAID','SUCCEEDED','REFUNDED'))) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Order status requires its settlement claim';
        END IF;
        IF (NEW.total_amount <> OLD.total_amount OR NEW.subtotal <> OLD.subtotal OR
            NEW.tax_amount <> OLD.tax_amount OR NEW.discount_amount <> OLD.discount_amount) AND EXISTS (
            SELECT 1 FROM payments WHERE restaurant_id=OLD.restaurant_id AND order_id=OLD.order_id
                AND (status IN ('SUCCEEDED','REFUNDED') OR (method='ONLINE' AND status='PENDING'))) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Order pricing is frozen by a payment attempt';
        END IF;
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_invoice_insert BEFORE INSERT ON invoices FOR EACH ROW
BEGIN
    IF NEW.billing_revision <> 1 OR NEW.currency IS NULL OR NEW.status <> 'ISSUED' THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invoice requires a compatible writer and currency snapshot';
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_invoice_update BEFORE UPDATE ON invoices FOR EACH ROW
BEGIN
    IF NEW.billing_revision <> OLD.billing_revision + 1 OR NOT (NEW.currency <=> OLD.currency) OR
       NEW.restaurant_id <> OLD.restaurant_id OR NEW.order_id <> OLD.order_id OR NEW.invoice_id <> OLD.invoice_id THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invoice writer is incompatible or changes its identity';
    END IF;
    IF NEW.status <> OLD.status AND NOT EXISTS (
        SELECT 1 FROM billing_order_settlement_claims c JOIN payments p ON p.payment_id=c.payment_id
        WHERE c.restaurant_id=OLD.restaurant_id AND c.order_id=OLD.order_id AND NOT c.historical_conflict
        AND ((NEW.status='PAID' AND p.status='SUCCEEDED') OR (NEW.status='VOID' AND p.status='REFUNDED'))) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invoice status requires its settlement claim';
    END IF;
    IF (NEW.total_amount <> OLD.total_amount OR NEW.subtotal <> OLD.subtotal OR
        NEW.tax_amount <> OLD.tax_amount OR NEW.discount_amount <> OLD.discount_amount) AND EXISTS (
        SELECT 1 FROM payments WHERE restaurant_id=OLD.restaurant_id AND order_id=OLD.order_id
            AND (status IN ('SUCCEEDED','REFUNDED') OR (method='ONLINE' AND status='PENDING'))) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invoice pricing is frozen by a payment attempt';
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_payment_insert BEFORE INSERT ON payments FOR EACH ROW
BEGIN
    IF NEW.billing_revision <> 1 OR NEW.invoice_id IS NULL OR
       (NEW.method='ONLINE' AND (NEW.status <> 'PENDING' OR NEW.provider <> 'RAZORPAY' OR
        NEW.provider_account_id IS NULL OR NEW.provider_account_id='' OR NEW.provider_order_id IS NULL OR
        NEW.provider_order_id='' OR NEW.provider_payment_id IS NOT NULL)) OR
       (NEW.method<>'ONLINE' AND (NEW.status <> 'SUCCEEDED' OR
        NEW.provider_account_id IS NOT NULL OR NEW.provider_order_id IS NOT NULL OR NEW.provider_payment_id IS NOT NULL)) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Unsupported payment writer or initial state';
    END IF;
    IF NOT EXISTS (SELECT 1 FROM invoices i JOIN orders o
        ON o.restaurant_id=i.restaurant_id AND o.order_id=i.order_id
        WHERE i.restaurant_id=NEW.restaurant_id AND i.order_id=NEW.order_id AND i.invoice_id=NEW.invoice_id
        AND i.status='ISSUED' AND o.status<>'CANCELLED' AND o.payment_status='UNPAID'
        AND i.total_amount=NEW.amount AND o.total_amount=NEW.amount AND i.currency=BINARY NEW.currency) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Payment requires its payable invoice snapshot';
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_payment_update BEFORE UPDATE ON payments FOR EACH ROW
BEGIN
    IF NEW.billing_revision <> OLD.billing_revision + 1 OR NEW.payment_id <> OLD.payment_id OR
       NEW.restaurant_id <> OLD.restaurant_id OR NEW.order_id <> OLD.order_id OR
       NOT (NEW.invoice_id <=> OLD.invoice_id) OR NEW.method <> OLD.method OR NEW.provider <> OLD.provider OR
       NOT (NEW.provider_account_id <=> OLD.provider_account_id) OR NOT (NEW.provider_order_id <=> OLD.provider_order_id) OR
       NEW.amount <> OLD.amount OR BINARY NEW.currency <> BINARY OLD.currency OR
       (OLD.provider_payment_id IS NOT NULL AND NOT (NEW.provider_payment_id <=> OLD.provider_payment_id)) OR
       (OLD.provider_payment_id IS NULL AND NEW.provider_payment_id IS NOT NULL AND
        (OLD.method <> 'ONLINE' OR NEW.status NOT IN ('SUCCEEDED','REFUNDED'))) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Payment writer is incompatible or changes the attempt snapshot';
    END IF;
    IF (OLD.status='REFUNDED' AND NEW.status<>'REFUNDED') OR
       (OLD.status='SUCCEEDED' AND NEW.status NOT IN ('SUCCEEDED','REFUNDED')) OR
       (NEW.status='REFUNDED' AND OLD.status='SUCCEEDED' AND NOT EXISTS (
            SELECT 1 FROM billing_order_settlement_claims WHERE restaurant_id=OLD.restaurant_id AND order_id=OLD.order_id
            AND payment_id=OLD.payment_id AND NOT historical_conflict)) OR
       (OLD.status NOT IN ('SUCCEEDED','REFUNDED') AND NEW.status IN ('SUCCEEDED','REFUNDED') AND
            (OLD.method <> 'ONLINE' OR NEW.provider_payment_id IS NULL OR NEW.provider_payment_id='')) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invalid payment settlement transition';
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_claim_insert AFTER INSERT ON payments FOR EACH ROW
BEGIN
    IF NEW.status IN ('SUCCEEDED','REFUNDED') THEN
        INSERT INTO billing_order_settlement_claims (restaurant_id, order_id, payment_id)
        VALUES (NEW.restaurant_id, NEW.order_id, NEW.payment_id);
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_claim_update AFTER UPDATE ON payments FOR EACH ROW
BEGIN
    IF OLD.status NOT IN ('SUCCEEDED','REFUNDED') AND NEW.status IN ('SUCCEEDED','REFUNDED') THEN
        INSERT INTO billing_order_settlement_claims (restaurant_id, order_id, payment_id)
        VALUES (NEW.restaurant_id, NEW.order_id, NEW.payment_id);
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_event_insert BEFORE INSERT ON payment_events FOR EACH ROW
BEGIN
    IF NEW.billing_revision <> 1 OR
       (NEW.provider IS NOT NULL AND (NEW.provider_account_id IS NULL OR NEW.payload_sha256 IS NULL)) OR
       (NEW.provider IS NULL AND EXISTS (SELECT 1 FROM payments WHERE restaurant_id=NEW.restaurant_id
         AND payment_id=NEW.payment_id AND method='ONLINE')) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Payment event requires compatible writer and scope';
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing009_event_update BEFORE UPDATE ON payment_events FOR EACH ROW
BEGIN
    IF NEW.event_id <> OLD.event_id OR NEW.restaurant_id <> OLD.restaurant_id OR NEW.payment_id <> OLD.payment_id OR
       BINARY NEW.provider_event_id <> BINARY OLD.provider_event_id OR NOT (NEW.provider <=> OLD.provider) OR
       NOT (NEW.provider_account_id <=> OLD.provider_account_id) OR NOT (NEW.payload_json <=> OLD.payload_json) OR
       NEW.processed_at <> OLD.processed_at OR
       (OLD.payload_sha256 IS NOT NULL AND NOT (NEW.payload_sha256 <=> OLD.payload_sha256)) OR
       ((NEW.event_type <> OLD.event_type OR NEW.processing_status <> OLD.processing_status OR
         NOT (NEW.payload_sha256 <=> OLD.payload_sha256)) AND NEW.billing_revision <> OLD.billing_revision + 1) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Payment event writer is incompatible or alters evidence';
    END IF;
END$$

DELIMITER ;

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('009', 'Fence billing writes, bind exact provider references and enforce one order settlement');
