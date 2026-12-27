-- Created by the scoped migrator. Grant only EXECUTE to the operator login.
CREATE TABLE IF NOT EXISTS first_super_admin_bootstrap (
    lock_id TINYINT UNSIGNED NOT NULL PRIMARY KEY CHECK (lock_id = 1),
    completed_at DATETIME(3) NULL
) ENGINE=InnoDB;

INSERT IGNORE INTO first_super_admin_bootstrap (lock_id) VALUES (1);

DELIMITER $$

CREATE PROCEDURE IF NOT EXISTS bootstrap_first_super_admin(
    IN admin_email VARCHAR(255), IN admin_password_hash VARCHAR(255))
SQL SECURITY DEFINER
BEGIN
    DECLARE completed DATETIME(3);
    DECLARE gate_found TINYINT UNSIGNED DEFAULT 0;
    DECLARE EXIT HANDLER FOR SQLEXCEPTION
    BEGIN
        ROLLBACK;
        RESIGNAL;
    END;

    IF admin_email IS NULL OR admin_email = '' OR admin_password_hash IS NULL OR
       NOT REGEXP_LIKE(admin_password_hash, '^[$]argon2id[$]v=19[$]', 'c') THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT = 'Invalid bootstrap input';
    END IF;

    START TRANSACTION;
    SELECT lock_id, completed_at INTO gate_found, completed
    FROM first_super_admin_bootstrap WHERE lock_id = 1 FOR UPDATE;
    IF gate_found <> 1 THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT = 'Bootstrap gate is missing';
    END IF;
    IF completed IS NOT NULL OR EXISTS (SELECT 1 FROM platform_roles WHERE role = 'SUPER_ADMIN') THEN
        ROLLBACK;
        SELECT 'admin_exists' AS outcome;
    ELSEIF EXISTS (SELECT 1 FROM users WHERE email = admin_email) THEN
        ROLLBACK;
        SELECT 'account_exists' AS outcome;
    ELSE
        INSERT INTO users (name, email, password_hash, email_verified_at, status)
        VALUES ('Platform Super Admin', admin_email, admin_password_hash, UTC_TIMESTAMP(3), 'ACTIVE');
        INSERT INTO platform_roles (user_id, role) VALUES (LAST_INSERT_ID(), 'SUPER_ADMIN');
        UPDATE first_super_admin_bootstrap SET completed_at = UTC_TIMESTAMP(3) WHERE lock_id = 1;
        COMMIT;
        SELECT 'created' AS outcome;
    END IF;
END$$

DELIMITER ;

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('014', 'Add operator-only first Super Admin bootstrap');
