WITH protected_tables AS (
    SELECT table_name FROM information_schema.tables WHERE table_schema=DATABASE() AND table_name IN
    ('orders','invoices','payments','payment_events','billing_order_settlement_claims','payment_refunds',
     'payment_reconciliations','payment_compensation_attempts','payment_reconciliation_reviews',
     'payment_event_security_conflicts','schema_migrations','restaurants','users','restaurant_members',
     'roles','permissions','role_permissions','platform_roles','email_verification_tokens','password_reset_tokens','refresh_tokens',
     'first_super_admin_bootstrap','refund_requests','password_reset_otps')
), definitions AS (
    SELECT CONCAT('trigger:',trigger_name) object_key,
        JSON_ARRAY(event_object_table,event_manipulation,action_timing,action_order,sql_mode,
            REPLACE(action_statement,CHAR(13),'')) definition_bytes, definer object_definer
    FROM information_schema.triggers WHERE trigger_schema=DATABASE()
      AND event_object_table IN (SELECT table_name FROM protected_tables)
    UNION ALL
    SELECT CONCAT('routine:',routine_name),
        IF(routine_definition IS NULL,NULL,JSON_ARRAY(routine_type,security_type,sql_mode,is_deterministic,
            sql_data_access,REPLACE(routine_definition,CHAR(13),''))),definer
    FROM information_schema.routines WHERE routine_schema=DATABASE()
      AND (REGEXP_LIKE(routine_name,'^billing[0-9]+_','c') OR routine_name='bootstrap_first_super_admin')
    UNION ALL
    SELECT CONCAT('parameter:',specific_name,':',ordinal_position),
        JSON_ARRAY(parameter_mode,parameter_name,dtd_identifier,collation_name),NULL
    FROM information_schema.parameters WHERE specific_schema=DATABASE()
      AND (REGEXP_LIKE(specific_name,'^billing[0-9]+_','c') OR specific_name='bootstrap_first_super_admin')
    UNION ALL
    SELECT CONCAT('view:',table_name),
        IF(view_definition IS NULL,NULL,JSON_ARRAY(security_type,check_option,
            REPLACE(view_definition,CONCAT('`',DATABASE(),'`.'),''))),definer
    FROM information_schema.views WHERE table_schema=DATABASE() AND table_name IN ('billing010_proofs','billing010_schema_objects')
    UNION ALL
    SELECT CONCAT('table:',table_name),JSON_ARRAY(engine,table_type,table_collation),NULL
    FROM information_schema.tables WHERE table_schema=DATABASE() AND table_name IN (SELECT table_name FROM protected_tables)
    UNION ALL
    SELECT CONCAT('column:',table_name,':',column_name),
        JSON_ARRAY(ordinal_position,column_type,is_nullable,column_default,extra,collation_name,generation_expression),NULL
    FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name IN (SELECT table_name FROM protected_tables)
    UNION ALL
    SELECT CONCAT('index:',table_name,':',index_name,':',seq_in_index),
        JSON_ARRAY(non_unique,column_name,sub_part,collation,index_type,is_visible,expression),NULL
    FROM information_schema.statistics WHERE table_schema=DATABASE() AND table_name IN (SELECT table_name FROM protected_tables)
    UNION ALL
    SELECT CONCAT('constraint:',table_name,':',constraint_name),JSON_ARRAY(constraint_type,enforced),NULL
    FROM information_schema.table_constraints WHERE table_schema=DATABASE() AND table_name IN (SELECT table_name FROM protected_tables)
    UNION ALL
    SELECT CONCAT('foreign-key:',k.table_name,':',k.constraint_name,':',k.ordinal_position),
        JSON_ARRAY(k.column_name,k.position_in_unique_constraint,k.referenced_table_name,k.referenced_column_name,
          IF(k.referenced_table_schema=DATABASE(),'local',k.referenced_table_schema),
          r.unique_constraint_name,r.match_option,r.update_rule,r.delete_rule),NULL
    FROM information_schema.key_column_usage k
    JOIN information_schema.referential_constraints r ON r.constraint_schema=k.constraint_schema
      AND r.table_name=k.table_name AND r.constraint_name=k.constraint_name
    WHERE k.table_schema=DATABASE() AND k.table_name IN (SELECT table_name FROM protected_tables)
    UNION ALL
    SELECT CONCAT('check:',t.table_name,':',t.constraint_name),JSON_ARRAY(c.check_clause),NULL
    FROM information_schema.table_constraints t JOIN information_schema.check_constraints c
      ON c.constraint_schema=t.constraint_schema AND c.constraint_name=t.constraint_name
    WHERE t.table_schema=DATABASE() AND t.constraint_type='CHECK' AND t.table_name IN (SELECT table_name FROM protected_tables)
    UNION ALL
    SELECT CONCAT('migration:',version),JSON_ARRAY(version),NULL FROM schema_migrations
)
SELECT object_key,SHA2(CAST(definition_bytes AS CHAR CHARACTER SET utf8mb4),256) AS fingerprint,object_definer
FROM definitions ORDER BY BINARY object_key
