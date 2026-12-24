-- The unprivileged caller sees only a verdict. The installer owns metadata inspection.
DELIMITER $$
CREATE PROCEDURE IF NOT EXISTS billing011_verify(IN expected_definer VARCHAR(128), IN expected_bodies JSON,
    OUT compatible TINYINT)
SQL SECURITY DEFINER READS SQL DATA
BEGIN
    SET compatible=0;
    IF BINARY CURRENT_USER() <> BINARY expected_definer OR JSON_LENGTH(expected_bodies) <> 20 OR
       (SELECT COUNT(*) FROM schema_migrations WHERE version IN ('006','007','008','009','010','011')) <> 6 THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Billing readiness installer or migration version differs';
    END IF;
    IF EXISTS (SELECT 1 FROM JSON_TABLE(expected_bodies, '$.*' COLUMNS (digest CHAR(64) PATH '$')) j
        WHERE j.digest IS NULL) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Billing readiness definition manifest is invalid';
    END IF;
    IF (SELECT COUNT(*) FROM information_schema.triggers WHERE trigger_schema=DATABASE()
            AND LEFT(trigger_name,11)='billing009_') <> 10 OR
       (SELECT COUNT(*) FROM information_schema.routines WHERE routine_schema=DATABASE()
            AND (LEFT(routine_name,11)='billing010_' OR routine_name='billing011_verify')
            AND BINARY definer=BINARY expected_definer AND security_type='DEFINER') <> 10 OR
       EXISTS (SELECT 1 FROM information_schema.triggers WHERE trigger_schema=DATABASE() AND LEFT(trigger_name,11)='billing009_'
            AND NOT (SHA2(REPLACE(action_statement,CHAR(13),''),256) <=>
                JSON_UNQUOTE(JSON_EXTRACT(expected_bodies,CONCAT('$.',trigger_name))))) OR
       EXISTS (SELECT 1 FROM information_schema.routines WHERE routine_schema=DATABASE()
            AND (LEFT(routine_name,11)='billing010_' OR routine_name='billing011_verify')
            AND NOT (SHA2(REPLACE(routine_definition,CHAR(13),''),256) <=>
                JSON_UNQUOTE(JSON_EXTRACT(expected_bodies,CONCAT('$.',routine_name))))) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Billing trigger or routine definition differs';
    END IF;
    IF (SELECT GROUP_CONCAT(column_name ORDER BY seq_in_index) FROM information_schema.statistics
        WHERE table_schema=DATABASE() AND table_name='billing_order_settlement_claims' AND index_name='PRIMARY' AND non_unique=0)
           <> 'restaurant_id,order_id' OR NOT EXISTS (SELECT 1 FROM information_schema.statistics
             WHERE table_schema=DATABASE() AND table_name='billing_order_settlement_claims' AND index_name='PRIMARY') OR
       (SELECT COUNT(*) FROM information_schema.key_column_usage WHERE table_schema=DATABASE()
            AND table_name='payments' AND constraint_name='fk_payment_exact_invoice' AND referenced_table_name='invoices'
            AND table_schema=referenced_table_schema AND column_name=referenced_column_name
            AND column_name IN ('restaurant_id','order_id','invoice_id')) <> 3 OR
       NOT EXISTS (SELECT 1 FROM billing010_schema_manifest) OR
       EXISTS (SELECT 1 FROM billing010_schema_manifest m LEFT JOIN billing010_schema_objects o
            ON m.object_key=BINARY o.object_key AND m.fingerprint=o.fingerprint WHERE o.object_key IS NULL) OR
       EXISTS (SELECT 1 FROM billing010_schema_objects o LEFT JOIN billing010_schema_manifest m
            ON m.object_key=BINARY o.object_key AND m.fingerprint=o.fingerprint WHERE m.object_key IS NULL) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Billing constraints or sealed schema definitions differ';
    END IF;
    SET compatible=1;
END$$
DELIMITER ;

INSERT IGNORE INTO schema_migrations (version,description)
VALUES ('011','Verify billing database definitions under an isolated readiness definer');
