-- Offline refunds are recorded only after independent approval.
CREATE TABLE IF NOT EXISTS refund_requests (
    request_id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    restaurant_id BIGINT UNSIGNED NOT NULL,
    payment_id BIGINT UNSIGNED NOT NULL,
    requested_by BIGINT UNSIGNED NOT NULL,
    reason VARCHAR(240) NOT NULL,
    status ENUM('PENDING','APPROVING','REFUNDED','REJECTED') NOT NULL DEFAULT 'PENDING',
    decided_by BIGINT UNSIGNED NULL,
    decision_note VARCHAR(240) NULL,
    requested_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    decided_at DATETIME(3) NULL,
    PRIMARY KEY (request_id),
    KEY idx_refund_requests_payment (restaurant_id,payment_id,status),
    CONSTRAINT fk_refund_requests_payment FOREIGN KEY (restaurant_id,payment_id)
        REFERENCES payments (restaurant_id,payment_id) ON DELETE RESTRICT,
    CONSTRAINT fk_refund_requests_requester FOREIGN KEY (restaurant_id,requested_by)
        REFERENCES restaurant_members (restaurant_id,user_id) ON DELETE RESTRICT,
    CONSTRAINT fk_refund_requests_decider FOREIGN KEY (restaurant_id,decided_by)
        REFERENCES restaurant_members (restaurant_id,user_id) ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT IGNORE INTO permissions (permission_code,description) VALUES
    ('billing.refund.request','Request an offline refund'),
    ('billing.refund.approve','Approve or reject another user''s offline refund request');
INSERT IGNORE INTO role_permissions (role_code,permission_code) VALUES
    ('CASHIER','billing.refund.request'),('OWNER','billing.refund.request'),
    ('MANAGER','billing.refund.request'),('OWNER','billing.refund.approve'),
    ('MANAGER','billing.refund.approve');

DELIMITER $$
-- Existing finance procedure remains pinned. Its offline refund transition now requires
-- the transient approval state, visible only inside the approval transaction.
CREATE TRIGGER IF NOT EXISTS billing015_refund_gate BEFORE UPDATE ON payments FOR EACH ROW
FOLLOWS billing009_payment_update
BEGIN
    IF OLD.method<>'ONLINE' AND OLD.status='SUCCEEDED' AND NEW.status='REFUNDED' AND
       NOT EXISTS (SELECT 1 FROM refund_requests q
          JOIN restaurant_members m ON m.restaurant_id=q.restaurant_id AND m.user_id=q.decided_by
          JOIN role_permissions rp ON rp.role_code=m.role AND rp.permission_code='billing.refund.approve'
          WHERE q.restaurant_id=OLD.restaurant_id AND q.payment_id=OLD.payment_id
            AND q.status='APPROVING' AND q.requested_by<>q.decided_by
            AND m.status='ACTIVE' AND m.role IN ('OWNER','MANAGER')) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Independent refund approval required';
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing015_refund_request(
    IN t BIGINT UNSIGNED, IN p BIGINT UNSIGNED, IN actor BIGINT UNSIGNED, IN why VARCHAR(240))
SQL SECURITY DEFINER
BEGIN
    DECLARE o BIGINT UNSIGNED DEFAULT NULL;
    DECLARE qid BIGINT UNSIGNED;
    DECLARE EXIT HANDLER FOR SQLEXCEPTION BEGIN ROLLBACK; RESIGNAL; END;
    START TRANSACTION;
    SELECT order_id INTO o FROM payments WHERE restaurant_id=t AND payment_id=p;
    IF o IS NULL THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Refund payment not found'; END IF;
    CALL billing010_lock(t,o,p);
    IF why IS NULL OR CHAR_LENGTH(TRIM(why))=0 OR
       NOT EXISTS (SELECT 1 FROM restaurant_members m JOIN role_permissions rp ON rp.role_code=m.role
          AND rp.permission_code='billing.refund.request' WHERE m.restaurant_id=t AND m.user_id=actor
          AND m.status='ACTIVE' AND m.role IN ('OWNER','MANAGER','CASHIER') FOR SHARE) OR
       NOT EXISTS (SELECT 1 FROM payments a JOIN invoices v ON v.restaurant_id=a.restaurant_id
          AND v.order_id=a.order_id AND v.invoice_id=a.invoice_id
          JOIN orders x ON x.restaurant_id=a.restaurant_id AND x.order_id=a.order_id
          WHERE a.restaurant_id=t AND a.payment_id=p AND a.method<>'ONLINE' AND a.status='SUCCEEDED'
            AND v.status='PAID' AND x.payment_status='PAID' AND a.amount=v.total_amount AND a.amount=x.total_amount
            AND BINARY a.currency=BINARY v.currency FOR SHARE) OR
       EXISTS (SELECT 1 FROM payments WHERE restaurant_id=t AND order_id=o AND payment_id<>p AND status IN ('SUCCEEDED','REFUNDED') FOR SHARE) OR
       EXISTS (SELECT 1 FROM refund_requests WHERE restaurant_id=t AND payment_id=p AND status IN ('PENDING','APPROVING') FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Refund request is invalid or already pending';
    END IF;
    INSERT INTO refund_requests (restaurant_id,payment_id,requested_by,reason) VALUES(t,p,actor,why);
    SET qid=LAST_INSERT_ID();
    INSERT INTO audit_logs (restaurant_id,actor_user_id,action,entity_type,entity_id,metadata_json)
       VALUES(t,actor,'REFUND_REQUESTED','payments',p,JSON_OBJECT('reason',why));
    COMMIT;
    SELECT * FROM refund_requests WHERE restaurant_id=t AND payment_id=p AND request_id=qid;
END$$

CREATE PROCEDURE IF NOT EXISTS billing015_refund_decide(
    IN t BIGINT UNSIGNED, IN p BIGINT UNSIGNED, IN qid BIGINT UNSIGNED,
    IN actor BIGINT UNSIGNED, IN decision VARCHAR(12), IN note VARCHAR(240), IN event_id VARCHAR(150))
SQL SECURITY DEFINER
BEGIN
    DECLARE o BIGINT UNSIGNED DEFAULT NULL;
    DECLARE inv BIGINT UNSIGNED DEFAULT NULL;
    DECLARE why VARCHAR(240) DEFAULT NULL;
    DECLARE EXIT HANDLER FOR SQLEXCEPTION BEGIN ROLLBACK; RESIGNAL; END;
    START TRANSACTION;
    SELECT order_id,invoice_id INTO o,inv FROM payments WHERE restaurant_id=t AND payment_id=p;
    IF o IS NULL THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Refund payment not found'; END IF;
    CALL billing010_lock(t,o,p);
    IF decision IS NULL OR decision NOT IN ('APPROVE','REJECT') OR
       note IS NULL OR CHAR_LENGTH(TRIM(note))=0 OR
       NOT EXISTS (SELECT 1 FROM restaurant_members m JOIN role_permissions rp ON rp.role_code=m.role
          AND rp.permission_code='billing.refund.approve' WHERE m.restaurant_id=t AND m.user_id=actor
          AND m.status='ACTIVE' AND m.role IN ('OWNER','MANAGER') FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invalid refund decision';
    END IF;
    SELECT reason INTO why FROM refund_requests WHERE restaurant_id=t AND payment_id=p
       AND request_id=qid AND status='PENDING' AND requested_by<>actor FOR UPDATE;
    IF why IS NULL THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='No independent pending approval'; END IF;
    UPDATE refund_requests SET status=IF(decision='APPROVE','APPROVING','REJECTED'),
       decided_by=actor,decision_note=note,decided_at=UTC_TIMESTAMP(3)
       WHERE restaurant_id=t AND payment_id=p AND request_id=qid;
    IF decision='APPROVE' THEN
        IF EXISTS (SELECT 1 FROM payments WHERE restaurant_id=t AND order_id=o AND payment_id<>p
            AND status IN ('SUCCEEDED','REFUNDED') FOR SHARE) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Conflicting settled payment';
        END IF;
        CALL billing010_finance(t,o,p,inv,'','OFFLINE_REFUND',0,0,actor,event_id,why);
        UPDATE refund_requests SET status='REFUNDED' WHERE restaurant_id=t AND payment_id=p AND request_id=qid;
        INSERT INTO audit_logs (restaurant_id,actor_user_id,action,entity_type,entity_id,metadata_json)
          VALUES(t,actor,'PAYMENT_REFUNDED','payments',p,JSON_OBJECT('requestId',qid,'reason',why,'decisionNote',note));
    END IF;
    INSERT INTO audit_logs (restaurant_id,actor_user_id,action,entity_type,entity_id,metadata_json)
       VALUES(t,actor,IF(decision='APPROVE','REFUND_APPROVED','REFUND_REJECTED'),'payments',p,
          JSON_OBJECT('requestId',qid,'decisionNote',note));
    COMMIT;
    SELECT * FROM refund_requests WHERE restaurant_id=t AND payment_id=p AND request_id=qid;
END$$
DELIMITER ;
INSERT IGNORE INTO schema_migrations (version,description) VALUES ('015','Independent offline refund approvals');
