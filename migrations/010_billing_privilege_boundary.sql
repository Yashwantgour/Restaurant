-- Apply with billing writers drained. Routines are caller-transaction scoped.
DELIMITER $$

CREATE PROCEDURE IF NOT EXISTS billing010_lock(IN t BIGINT UNSIGNED, IN o BIGINT UNSIGNED, IN p BIGINT UNSIGNED)
SQL SECURITY DEFINER
BEGIN
    DECLARE locked_id BIGINT UNSIGNED;
    SELECT order_id INTO locked_id FROM orders WHERE restaurant_id=t AND order_id=o FOR UPDATE;
    SELECT invoice_id INTO locked_id FROM invoices WHERE restaurant_id=t AND order_id=o FOR UPDATE;
    IF p <> 0 THEN
        SELECT payment_id INTO locked_id FROM payments WHERE restaurant_id=t AND order_id=o AND payment_id=p FOR UPDATE;
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing010_price(IN t BIGINT UNSIGNED, IN o BIGINT UNSIGNED,
    IN number_text VARCHAR(50), IN sub DECIMAL(12,2), IN discount DECIMAL(12,2),
    IN tax DECIMAL(12,2), IN total DECIMAL(12,2), IN curr CHAR(3))
SQL SECURITY DEFINER
BEGIN
    CALL billing010_lock(t,o,0);
    IF total<>sub-discount+tax OR NOT EXISTS (SELECT 1 FROM orders WHERE restaurant_id=t AND order_id=o
        AND status<>'CANCELLED' AND payment_status='UNPAID' AND subtotal=sub FOR SHARE) OR
        EXISTS (SELECT 1 FROM payments WHERE restaurant_id=t AND order_id=o AND
            (status IN ('SUCCEEDED','REFUNDED') OR (method='ONLINE' AND status='PENDING')) FOR SHARE) OR
        NOT EXISTS (SELECT 1 FROM restaurants WHERE restaurant_id=t AND BINARY currency=BINARY curr FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invoice is not eligible for the requested pricing';
    END IF;
    UPDATE orders SET discount_amount=discount,tax_amount=tax,total_amount=total,billing_revision=billing_revision+1
        WHERE restaurant_id=t AND order_id=o;
    IF EXISTS (SELECT 1 FROM invoices WHERE restaurant_id=t AND order_id=o FOR SHARE) THEN
        IF NOT EXISTS (SELECT 1 FROM invoices WHERE restaurant_id=t AND order_id=o
            AND status='ISSUED' AND currency IS NOT NULL FOR SHARE) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Existing invoice snapshot cannot be repriced';
        END IF;
        UPDATE invoices SET tax_amount=tax,discount_amount=discount,total_amount=total,billing_revision=billing_revision+1
            WHERE restaurant_id=t AND order_id=o;
    ELSE
        INSERT INTO invoices (restaurant_id,order_id,invoice_number,subtotal,tax_amount,discount_amount,total_amount,
            currency,status,billing_revision) VALUES (t,o,number_text,sub,tax,discount,total,curr,'ISSUED',1);
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing010_start(IN t BIGINT UNSIGNED, IN o BIGINT UNSIGNED,
    IN actor BIGINT UNSIGNED, IN i BIGINT UNSIGNED, IN meth VARCHAR(8), IN prov VARBINARY(200),
    IN acct VARBINARY(120), IN provider_order VARBINARY(120), IN amt DECIMAL(12,2), IN curr CHAR(3))
SQL SECURITY DEFINER
BEGIN
    CALL billing010_lock(t,o,0);
    IF NOT EXISTS (SELECT 1 FROM restaurant_members WHERE restaurant_id=t AND user_id=actor AND status='ACTIVE' FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Billing actor is outside the tenant';
    END IF;
    INSERT INTO payments (restaurant_id,order_id,invoice_id,method,provider,provider_account_id,provider_order_id,
        amount,currency,status,billing_revision) VALUES (t,o,i,meth,prov,NULLIF(acct,''),NULLIF(provider_order,''),
            amt,curr,IF(meth='ONLINE','PENDING','SUCCEEDED'),1);
    IF meth<>'ONLINE' THEN
        UPDATE invoices SET status='PAID',billing_revision=billing_revision+1 WHERE restaurant_id=t AND invoice_id=i;
        UPDATE orders SET payment_status='PAID',billing_revision=billing_revision+1 WHERE restaurant_id=t AND order_id=o;
    END IF;
END$$

-- This entry point is granted only to the authenticated webhook verifier login.
CREATE PROCEDURE IF NOT EXISTS billing010_receive(IN t BIGINT UNSIGNED, IN p BIGINT UNSIGNED, IN eid VARCHAR(150),
    IN et VARCHAR(80), IN body JSON, IN prov VARBINARY(50), IN acct VARBINARY(120), IN digest CHAR(64))
SQL SECURITY DEFINER
BEGIN
    IF NOT REGEXP_LIKE(digest,'^[0-9a-f]{64}$','c') OR
       NOT (BINARY JSON_UNQUOTE(JSON_EXTRACT(body,'$.eventId')) <=> BINARY eid) OR
       NOT (BINARY JSON_UNQUOTE(JSON_EXTRACT(body,'$.eventType')) <=> BINARY et) OR
       NOT (BINARY JSON_UNQUOTE(JSON_EXTRACT(body,'$.provider')) <=> prov) OR
       NOT (BINARY JSON_UNQUOTE(JSON_EXTRACT(body,'$.providerAccountId')) <=> acct) OR NOT EXISTS (
        SELECT 1 FROM payments WHERE restaurant_id=t AND payment_id=p AND method='ONLINE'
          AND provider=prov AND provider_account_id=acct
          AND provider_order_id=BINARY JSON_UNQUOTE(JSON_EXTRACT(body,'$.providerOrderId')) FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Provider receipt binding is invalid';
    END IF;
    INSERT INTO payment_events (restaurant_id,payment_id,provider_event_id,event_type,payload_json,
        provider,provider_account_id,payload_sha256,processing_status,billing_revision)
    VALUES(t,p,eid,et,body,prov,acct,digest,'RECEIVED',1) ON DUPLICATE KEY UPDATE event_id=event_id;
END$$

CREATE OR REPLACE SQL SECURITY DEFINER VIEW billing010_proofs AS
SELECT e.event_id,e.restaurant_id,e.payment_id,
    CAST(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.providerPaymentId')) AS BINARY) AS provider_ref,
    CASE WHEN e.event_type IN ('payment.captured','payment.succeeded','payment.capture_conflict')
         THEN 'CAPTURE' ELSE 'REFUND' END AS proof_kind
FROM payment_events e JOIN payments a ON a.restaurant_id=e.restaurant_id AND a.payment_id=e.payment_id
WHERE a.method='ONLINE'
      AND e.provider=a.provider AND e.provider_account_id=a.provider_account_id
      AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.providerOrderId'))=a.provider_order_id
      AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.currency'))=BINARY a.currency
      AND REGEXP_LIKE(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.amount')), '^[0-9]{1,16}([.][0-9]{1,2})?$', 'c')
      AND CAST(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.amount')) AS DECIMAL(22,2))=a.amount
      AND (e.payload_sha256 IS NOT NULL OR e.processing_status='LEGACY')
      AND (e.processing_status IN ('RECEIVED','PENDING','SETTLED','RESOLVED','REQUIRES_COMPENSATION','LEGACY'))
      AND e.event_type IN ('payment.captured','payment.succeeded','payment.capture_conflict','payment.refunded','refund.processed')$$

CREATE PROCEDURE IF NOT EXISTS billing010_finance(IN t BIGINT UNSIGNED, IN o BIGINT UNSIGNED,
    IN p BIGINT UNSIGNED, IN i BIGINT UNSIGNED, IN ref VARBINARY(120), IN op VARCHAR(16),
    IN capture_id BIGINT UNSIGNED, IN refund_id BIGINT UNSIGNED, IN actor BIGINT UNSIGNED,
    IN offline_event VARCHAR(150), IN reason_text VARCHAR(240))
SQL SECURITY DEFINER
BEGIN
    CALL billing010_lock(t,o,p);
    IF op IN ('CAPTURE','EARLY_REFUND') THEN
        IF NOT EXISTS (SELECT 1 FROM billing010_proofs b WHERE b.restaurant_id=t AND b.payment_id=p
                AND b.event_id=capture_id AND b.provider_ref=ref AND b.proof_kind='CAPTURE' FOR SHARE) OR (op='EARLY_REFUND' AND
           (NOT EXISTS (SELECT 1 FROM billing010_proofs b WHERE b.restaurant_id=t AND b.payment_id=p
                AND b.event_id=refund_id AND b.provider_ref=ref AND b.proof_kind='REFUND' FOR SHARE) OR NOT EXISTS (SELECT 1 FROM payment_reconciliations
               WHERE restaurant_id=t AND order_id=o AND payment_id=p AND provider_payment_id=ref
               AND refund_event_id=refund_id FOR SHARE))) OR NOT EXISTS (
            SELECT 1 FROM payments a JOIN invoices v ON v.restaurant_id=a.restaurant_id AND v.order_id=a.order_id
                AND v.invoice_id=a.invoice_id JOIN orders q ON q.restaurant_id=a.restaurant_id AND q.order_id=a.order_id
            WHERE a.restaurant_id=t AND a.order_id=o AND a.payment_id=p AND a.invoice_id=i
              AND a.status IN ('PENDING','FAILED') AND a.provider_payment_id IS NULL
              AND a.amount=v.total_amount AND a.amount=q.total_amount AND BINARY a.currency=BINARY v.currency
              AND v.status='ISSUED' AND q.status<>'CANCELLED' AND q.payment_status='UNPAID' FOR SHARE) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Capture is ineligible or lacks matching evidence';
        END IF;
        UPDATE payments SET provider_payment_id=ref,status=IF(op='CAPTURE','SUCCEEDED','REFUNDED'),
            billing_revision=billing_revision+1 WHERE restaurant_id=t AND payment_id=p;
    ELSEIF op IN ('REFUND','OFFLINE_REFUND') THEN
        IF NOT EXISTS (SELECT 1 FROM payments a JOIN invoices v ON v.restaurant_id=a.restaurant_id AND v.order_id=a.order_id
            AND v.invoice_id=a.invoice_id JOIN orders q ON q.restaurant_id=a.restaurant_id AND q.order_id=a.order_id
            WHERE a.restaurant_id=t AND a.order_id=o AND a.payment_id=p AND a.invoice_id=i AND a.status='SUCCEEDED'
              AND a.amount=v.total_amount AND a.amount=q.total_amount AND BINARY a.currency=BINARY v.currency
              AND v.status='PAID' AND q.payment_status='PAID' AND ((op='REFUND' AND a.method='ONLINE' AND a.provider_payment_id=ref)
                OR (op='OFFLINE_REFUND' AND a.method<>'ONLINE')) FOR SHARE) OR
           (op='REFUND' AND NOT EXISTS (SELECT 1 FROM billing010_proofs b WHERE b.restaurant_id=t AND b.payment_id=p
                AND b.event_id=refund_id AND b.provider_ref=ref AND b.proof_kind='REFUND' FOR SHARE)) OR
           (op='OFFLINE_REFUND' AND NOT EXISTS (SELECT 1 FROM restaurant_members WHERE restaurant_id=t
                AND user_id=actor AND status='ACTIVE' FOR SHARE)) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Refund is ineligible or lacks matching evidence';
        END IF;
        UPDATE payments SET status='REFUNDED',billing_revision=billing_revision+1 WHERE restaurant_id=t AND payment_id=p;
        IF op='OFFLINE_REFUND' THEN
            INSERT INTO payment_events (restaurant_id,payment_id,provider_event_id,event_type,payload_json,billing_revision)
            SELECT t,p,offline_event,'payment.refunded',JSON_OBJECT('reason',reason_text,'amount',CAST(amount AS CHAR),
                'currency',currency),1 FROM payments WHERE restaurant_id=t AND payment_id=p;
        END IF;
    ELSE
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Unsupported billing transition';
    END IF;
    UPDATE invoices SET status=IF(op='CAPTURE','PAID','VOID'),billing_revision=billing_revision+1
        WHERE restaurant_id=t AND order_id=o AND invoice_id=i;
    UPDATE orders SET payment_status=IF(op='CAPTURE','PAID','REFUNDED'),billing_revision=billing_revision+1
        WHERE restaurant_id=t AND order_id=o;
END$$

CREATE PROCEDURE IF NOT EXISTS billing010_event_state(IN eid BIGINT UNSIGNED, IN et VARCHAR(80),
    IN state_text VARCHAR(32), IN digest CHAR(64)) SQL SECURITY DEFINER
BEGIN
    IF digest<>'' THEN
        UPDATE payment_events SET payload_sha256=digest,billing_revision=billing_revision+1
        WHERE event_id=eid AND processing_status='LEGACY' AND payload_sha256 IS NULL;
    ELSE
        IF state_text='APPLIED' AND et='payment.failed' THEN
            UPDATE payments a JOIN payment_events e ON a.restaurant_id=e.restaurant_id AND a.payment_id=e.payment_id
            SET a.status='FAILED',a.billing_revision=a.billing_revision+1
            WHERE e.event_id=eid AND e.processing_status='RECEIVED' AND e.event_type='payment.failed'
                AND a.method='ONLINE' AND a.status='PENDING' AND a.provider=e.provider AND a.provider_account_id=e.provider_account_id;
        END IF;
        UPDATE payment_events SET processing_status=state_text,event_type=et,billing_revision=billing_revision+1
        WHERE event_id=eid AND processing_status='RECEIVED';
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing010_reconcile(IN t BIGINT UNSIGNED, IN o BIGINT UNSIGNED, IN p BIGINT UNSIGNED,
    IN prov VARBINARY(50), IN acct VARBINARY(120), IN ref VARBINARY(120), IN rid BIGINT UNSIGNED,
    IN capture_id BIGINT UNSIGNED, IN refund_id BIGINT UNSIGNED, IN state_text VARCHAR(32),
    IN reason_text VARCHAR(48), IN error_text VARCHAR(48)) SQL SECURITY DEFINER
BEGIN
    IF rid=0 THEN
        INSERT INTO payment_reconciliations (restaurant_id,order_id,payment_id,provider,provider_account_id,
            provider_payment_id,reason,amount,currency,status)
        SELECT t,o,p,prov,acct,ref,'AWAITING_CAPTURE',amount,currency,'PENDING' FROM payments
        WHERE restaurant_id=t AND order_id=o AND payment_id=p AND provider=prov AND provider_account_id=acct
        ON DUPLICATE KEY UPDATE reconciliation_id=reconciliation_id;
    ELSE
        IF (capture_id<>0 AND NOT EXISTS (SELECT 1 FROM billing010_proofs b WHERE b.restaurant_id=t AND b.payment_id=p
                AND b.event_id=capture_id AND b.provider_ref=ref AND b.proof_kind='CAPTURE' FOR SHARE)) OR
           (refund_id<>0 AND NOT EXISTS (SELECT 1 FROM billing010_proofs b WHERE b.restaurant_id=t AND b.payment_id=p
                AND b.event_id=refund_id AND b.provider_ref=ref AND b.proof_kind='REFUND' FOR SHARE)) OR
           (state_text='RESOLVED' AND NOT EXISTS (SELECT 1 FROM payment_reconciliations r
              WHERE r.reconciliation_id=rid AND r.restaurant_id=t AND r.order_id=o AND r.payment_id=p
                AND EXISTS (SELECT 1 FROM billing010_proofs b WHERE b.restaurant_id=t AND b.payment_id=p
                AND b.event_id=COALESCE(NULLIF(capture_id,0),r.capture_event_id) AND b.provider_ref=ref AND b.proof_kind='CAPTURE' FOR SHARE)
                AND EXISTS (SELECT 1 FROM billing010_proofs b WHERE b.restaurant_id=t AND b.payment_id=p
                AND b.event_id=COALESCE(NULLIF(refund_id,0),r.refund_event_id) AND b.provider_ref=ref AND b.proof_kind='REFUND' FOR SHARE) FOR SHARE)) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Reconciliation lacks matching capture or refund evidence';
        END IF;
        UPDATE payment_reconciliations SET capture_event_id=COALESCE(capture_event_id,NULLIF(capture_id,0)),
            refund_event_id=COALESCE(refund_event_id,NULLIF(refund_id,0)),status=state_text,
            reason=COALESCE(NULLIF(reason_text,''),reason),last_error_code=NULLIF(error_text,'')
        WHERE reconciliation_id=rid AND restaurant_id=t AND order_id=o AND payment_id=p
            AND provider=prov AND provider_account_id=acct AND provider_payment_id=ref
            AND (capture_event_id IS NULL OR capture_id=0 OR capture_event_id=capture_id)
            AND (refund_event_id IS NULL OR refund_id=0 OR refund_event_id=refund_id);
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing010_review(IN eid BIGINT UNSIGNED, IN prov VARBINARY(50),
    IN acct VARBINARY(120), IN ord VARBINARY(120), IN ref VARBINARY(120), IN event_key_bytes VARBINARY(150),
    IN digest CHAR(64), IN amt DECIMAL(22,2), IN curr CHAR(3), IN reason_text VARCHAR(48)) SQL SECURITY DEFINER
BEGIN
    INSERT INTO payment_reconciliation_reviews (event_id,provider,provider_account_id,provider_order_id,provider_payment_id,
        provider_event_key,payload_sha256,reported_amount,reported_currency,reason)
    VALUES(NULLIF(eid,0),prov,acct,ord,ref,event_key_bytes,digest,amt,curr,reason_text)
    ON DUPLICATE KEY UPDATE review_id=review_id;
END$$

CREATE PROCEDURE IF NOT EXISTS billing010_conflict(IN eid BIGINT UNSIGNED, IN t BIGINT UNSIGNED,
    IN p BIGINT UNSIGNED, IN digest CHAR(64)) SQL SECURITY DEFINER
BEGIN
    INSERT INTO payment_event_security_conflicts (event_id,submitted_restaurant_id,submitted_payment_id,submitted_payload_sha256)
    VALUES(eid,t,p,digest) ON DUPLICATE KEY UPDATE event_id=event_id;
END$$

DELIMITER ;

-- Metadata is read with the installer account's schema privileges. Application logins only read the view.
CREATE OR REPLACE SQL SECURITY DEFINER VIEW billing010_schema_objects AS
SELECT CONCAT('trigger:',trigger_name) AS object_key,
    SHA2(CONCAT_WS('|',event_object_table,event_manipulation,action_timing,action_order,definer,sql_mode,
        REPLACE(action_statement,CHAR(13),'')),256) AS fingerprint, definer AS object_definer
FROM information_schema.triggers WHERE trigger_schema=DATABASE()
  AND event_object_table IN ('orders','invoices','payments','payment_events','billing_order_settlement_claims','payment_reconciliations')
UNION ALL
SELECT CONCAT('routine:',routine_name),
    SHA2(CONCAT_WS('|',routine_type,security_type,definer,sql_mode,REPLACE(routine_definition,CHAR(13),'')),256),definer
FROM information_schema.routines WHERE routine_schema=DATABASE() AND LEFT(routine_name,11)='billing010_'
UNION ALL
SELECT CONCAT('routine-parameter:',specific_name,':',ordinal_position),
    SHA2(CONCAT_WS('|',parameter_mode,parameter_name,dtd_identifier),256),NULL
FROM information_schema.parameters WHERE specific_schema=DATABASE() AND LEFT(specific_name,11)='billing010_'
UNION ALL
SELECT CONCAT('view:',table_name), SHA2(CONCAT_WS('|',security_type,definer,REPLACE(view_definition,CHAR(13),'')),256),definer
FROM information_schema.views WHERE table_schema=DATABASE() AND table_name IN ('billing010_proofs','billing010_schema_objects')
UNION ALL
SELECT CONCAT('key:',table_name,':',index_name,':',seq_in_index),
    SHA2(CONCAT_WS('|',non_unique,column_name,sub_part,expression,index_type,is_visible),256),NULL
FROM information_schema.statistics WHERE table_schema=DATABASE() AND table_name IN
    ('orders','invoices','payments','payment_events','billing_order_settlement_claims','payment_reconciliations',
     'payment_event_security_conflicts','payment_reconciliation_reviews') AND non_unique=0
UNION ALL
SELECT CONCAT('fk:',k.table_name,':',k.constraint_name,':',k.ordinal_position),
    SHA2(CONCAT_WS('|',k.column_name,k.referenced_table_schema,k.referenced_table_name,k.referenced_column_name,
        r.update_rule,r.delete_rule),256),NULL
FROM information_schema.key_column_usage k JOIN information_schema.referential_constraints r
    ON r.constraint_schema=k.constraint_schema AND r.constraint_name=k.constraint_name AND r.table_name=k.table_name
WHERE k.table_schema=DATABASE() AND k.table_name IN
    ('orders','invoices','payments','payment_events','billing_order_settlement_claims','payment_reconciliations',
     'payment_event_security_conflicts','payment_reconciliation_reviews')
UNION ALL
SELECT CONCAT('column:',table_name,':',column_name),
    SHA2(CONCAT_WS('|',column_type,is_nullable,column_default,character_set_name,collation_name,extra,generation_expression),256),NULL
FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name IN
    ('orders','invoices','payments','payment_events','billing_order_settlement_claims','payment_reconciliations',
     'payment_event_security_conflicts','payment_reconciliation_reviews');

CREATE TABLE IF NOT EXISTS billing010_schema_manifest (
    object_key VARBINARY(300) PRIMARY KEY,
    fingerprint CHAR(64) CHARACTER SET ascii COLLATE ascii_bin NOT NULL
) ENGINE=InnoDB;

START TRANSACTION;
INSERT INTO billing010_schema_manifest (object_key,fingerprint)
SELECT object_key,fingerprint FROM billing010_schema_objects
WHERE NOT EXISTS (SELECT 1 FROM schema_migrations WHERE version='010');
INSERT IGNORE INTO schema_migrations (version,description)
VALUES ('010','Require isolated billing privileges and fingerprint database enforcement');
COMMIT;
