DELIMITER $$

CREATE TRIGGER IF NOT EXISTS billing012_provider_insert BEFORE INSERT ON payment_events FOR EACH ROW
BEGIN
    IF NEW.provider IS NOT NULL AND
       (NOT (BINARY NEW.event_type <=> BINARY JSON_UNQUOTE(JSON_EXTRACT(NEW.payload_json,'$.eventType'))) OR
        BINARY NEW.event_type NOT IN ('payment.captured','payment.succeeded','payment.failed','payment.refunded','refund.processed')) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Provider classification must match the receipt';
    END IF;
END$$

CREATE TRIGGER IF NOT EXISTS billing012_event_immutable BEFORE UPDATE ON payment_events FOR EACH ROW
BEGIN
    IF NOT (BINARY NEW.event_type <=> BINARY OLD.event_type) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Payment event classification is immutable';
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing012_event_state(IN eid BIGINT UNSIGNED, IN state_text VARCHAR(32),
    IN digest CHAR(64), IN body JSON)
SQL SECURITY DEFINER
BEGIN
    IF digest<>'' THEN
        IF NOT REGEXP_LIKE(digest,'^[0-9a-f]{64}$','c') THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invalid historical evidence digest';
        END IF;
        UPDATE payment_events SET payload_sha256=digest,billing_revision=billing_revision+1
        WHERE event_id=eid AND processing_status='LEGACY' AND payload_sha256 IS NULL AND payload_json=body;
    ELSE
        IF state_text IS NULL OR BINARY state_text NOT IN
           ('APPLIED','DUPLICATE','INVALID_CURRENCY','INVALID_AMOUNT','BINDING_CONFLICT','PENDING',
            'SETTLED','RESOLVED','REQUIRES_COMPENSATION','UNKNOWN_CURRENCY','MANUAL_REVIEW') THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invalid payment event processing state';
        END IF;
        IF state_text='APPLIED' THEN
            UPDATE payments a JOIN payment_events e ON a.restaurant_id=e.restaurant_id AND a.payment_id=e.payment_id
            SET a.status='FAILED',a.billing_revision=a.billing_revision+1
            WHERE e.event_id=eid AND e.processing_status='RECEIVED'
                AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.eventType'))='payment.failed'
                AND a.method='ONLINE' AND a.status='PENDING' AND a.provider=e.provider AND a.provider_account_id=e.provider_account_id;
        END IF;
        UPDATE payment_events SET processing_status=state_text,billing_revision=billing_revision+1
        WHERE event_id=eid AND processing_status='RECEIVED';
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing012_owner(IN t BIGINT UNSIGNED, IN target BIGINT UNSIGNED)
SQL SECURITY DEFINER
BEGIN
    DECLARE tenant BIGINT UNSIGNED DEFAULT NULL;
    SELECT restaurant_id INTO tenant FROM restaurants WHERE restaurant_id=t FOR UPDATE;
    IF tenant IS NULL OR EXISTS (SELECT 1 FROM restaurant_members WHERE restaurant_id=t FOR UPDATE)
       OR NOT EXISTS (SELECT 1 FROM users u JOIN restaurants r ON r.restaurant_id=t
                      WHERE u.user_id=target AND u.status='PENDING_VERIFICATION'
                        AND r.status='ACTIVE' AND BINARY r.email=BINARY u.email FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Owner bootstrap is not authorized';
    END IF;
    INSERT INTO restaurant_members (restaurant_id,user_id,role,status) VALUES(t,target,'OWNER','ACTIVE');
END$$

CREATE PROCEDURE IF NOT EXISTS billing012_membership(IN t BIGINT UNSIGNED, IN actor BIGINT UNSIGNED,
    IN target BIGINT UNSIGNED, IN op VARCHAR(8), IN requested_role VARCHAR(20), IN requested_status VARCHAR(10))
SQL SECURITY DEFINER
BEGIN
    DECLARE actor_role VARCHAR(20) DEFAULT NULL;
    DECLARE old_role VARCHAR(20) DEFAULT NULL;
    DECLARE old_status VARCHAR(10) DEFAULT NULL;
    DECLARE target_status VARCHAR(24) DEFAULT NULL;
    DECLARE tenant BIGINT UNSIGNED DEFAULT NULL;
    SELECT restaurant_id INTO tenant FROM restaurants WHERE restaurant_id=t AND status='ACTIVE' FOR UPDATE;
    SELECT rm.role INTO actor_role
    FROM restaurant_members rm JOIN users u ON u.user_id=rm.user_id
    JOIN role_permissions rp ON rp.role_code=rm.role AND rp.permission_code='employees.manage'
    WHERE rm.restaurant_id=t AND rm.user_id=actor AND rm.status='ACTIVE' AND u.status='ACTIVE' FOR SHARE;
    IF tenant IS NULL OR actor_role IS NULL OR op IS NULL OR BINARY op NOT IN ('ADD','RESTORE','ROLE','STATUS','REMOVE') THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Membership operation is not authorized';
    END IF;
    SELECT rm.role,rm.status INTO old_role,old_status FROM restaurant_members rm
    WHERE rm.restaurant_id=t AND rm.user_id=target FOR UPDATE;
    IF (op='ADD' AND old_status IS NOT NULL) OR
       (op='RESTORE' AND NOT (old_status <=> 'REMOVED')) OR
       (op IN ('ROLE','STATUS','REMOVE') AND (old_status IS NULL OR old_status='REMOVED')) OR
       (actor_role<>'OWNER' AND (old_role='OWNER' OR requested_role='OWNER')) OR
       (actor=target AND (op='REMOVE' OR (op='STATUS' AND requested_status<>'ACTIVE'))) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Membership target is not eligible';
    END IF;
    IF op IN ('ADD','RESTORE','ROLE') AND (requested_role IS NULL OR BINARY requested_role NOT IN
       ('OWNER','MANAGER','WAITER','CHEF','CASHIER','INVENTORY_MANAGER')) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Membership role is invalid';
    END IF;
    IF op IN ('ADD','RESTORE') THEN
        SELECT status INTO target_status FROM users WHERE user_id=target FOR SHARE;
        IF target_status IS NULL OR NOT (BINARY requested_status <=> BINARY IF(target_status='ACTIVE','ACTIVE','INVITED')) THEN
            SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Membership invitation status is invalid';
        END IF;
    ELSEIF op='STATUS' AND (requested_status IS NULL OR BINARY requested_status NOT IN ('ACTIVE','SUSPENDED')) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Membership status is invalid';
    END IF;
    IF old_role='OWNER' AND old_status='ACTIVE' AND
       (op='REMOVE' OR (op='ROLE' AND requested_role<>'OWNER') OR (op='STATUS' AND requested_status<>'ACTIVE')) AND
       NOT EXISTS (SELECT 1 FROM restaurant_members rm JOIN users u ON u.user_id=rm.user_id
           WHERE rm.restaurant_id=t AND rm.user_id<>target AND rm.role='OWNER' AND rm.status='ACTIVE'
             AND u.status='ACTIVE' FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='The last active owner is protected';
    END IF;
    IF op='ADD' THEN
        INSERT INTO restaurant_members (restaurant_id,user_id,role,status,invited_by_user_id)
        VALUES(t,target,requested_role,requested_status,actor);
    ELSE
        UPDATE restaurant_members SET role=IF(op IN ('RESTORE','ROLE'),requested_role,role),
            status=CASE op WHEN 'REMOVE' THEN 'REMOVED' WHEN 'ROLE' THEN status ELSE requested_status END,
            invited_by_user_id=IF(op='RESTORE',actor,invited_by_user_id)
        WHERE restaurant_id=t AND user_id=target;
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing012_accept_invite(IN proof CHAR(64), IN password_digest VARCHAR(255),
    IN display_name VARCHAR(120))
SQL SECURITY DEFINER
BEGIN
    DECLARE target BIGINT UNSIGNED DEFAULT NULL;
    SELECT e.user_id INTO target FROM email_verification_tokens e JOIN users u ON u.user_id=e.user_id
    WHERE BINARY e.token_hash=BINARY proof AND e.expires_at>UTC_TIMESTAMP(3) AND e.used_at IS NULL
      AND u.status='PENDING_VERIFICATION' AND EXISTS (
          SELECT 1 FROM restaurant_members WHERE user_id=e.user_id AND status='INVITED')
    FOR UPDATE;
    IF target IS NULL THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Invitation is not eligible for acceptance';
    END IF;
    UPDATE email_verification_tokens SET used_at=UTC_TIMESTAMP(3) WHERE token_hash=proof;
    UPDATE users SET name=COALESCE(NULLIF(display_name,''),name),password_hash=password_digest,
        status='ACTIVE',email_verified_at=COALESCE(email_verified_at,UTC_TIMESTAMP(3)) WHERE user_id=target;
    UPDATE restaurant_members SET status='ACTIVE' WHERE user_id=target AND status='INVITED';
END$$

CREATE PROCEDURE IF NOT EXISTS billing012_restaurant_status(IN actor BIGINT UNSIGNED,
    IN t BIGINT UNSIGNED, IN desired VARCHAR(12))
SQL SECURITY DEFINER
BEGIN
    IF desired IS NULL OR BINARY desired NOT IN ('ACTIVE','SUSPENDED','CLOSED') OR NOT EXISTS (
       SELECT 1 FROM platform_roles pr JOIN users u ON u.user_id=pr.user_id
       JOIN role_permissions rp ON rp.role_code=pr.role AND rp.permission_code='platform.restaurants.manage'
       WHERE pr.user_id=actor AND u.status='ACTIVE' FOR SHARE) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Restaurant status change is not authorized';
    END IF;
    UPDATE restaurants SET status=desired WHERE restaurant_id=t;
END$$

CREATE OR REPLACE SQL SECURITY DEFINER VIEW billing010_proofs AS
SELECT e.event_id,e.restaurant_id,e.payment_id,
    CAST(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.providerPaymentId')) AS BINARY) AS provider_ref,
    CASE WHEN BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.eventType')) IN ('payment.captured','payment.succeeded')
         THEN 'CAPTURE' ELSE 'REFUND' END AS proof_kind
FROM payment_events e JOIN payments a ON a.restaurant_id=e.restaurant_id AND a.payment_id=e.payment_id
WHERE a.method='ONLINE'
      AND e.provider=a.provider AND e.provider_account_id=a.provider_account_id
      AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.providerOrderId'))=a.provider_order_id
      AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.currency'))=BINARY a.currency
      AND REGEXP_LIKE(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.amount')), '^[0-9]{1,16}([.][0-9]{1,2})?$', 'c')
      AND CAST(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.amount')) AS DECIMAL(22,2))=a.amount
      AND (e.payload_sha256 IS NOT NULL OR e.processing_status='LEGACY')
      AND e.processing_status IN ('RECEIVED','PENDING','SETTLED','RESOLVED','REQUIRES_COMPENSATION','LEGACY')
      AND BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.eventType'))
          IN ('payment.captured','payment.succeeded','payment.refunded','refund.processed')$$

DELIMITER ;
INSERT IGNORE INTO schema_migrations (version,description)
VALUES ('012','Protect billing authorization and bind provider evidence classification');
