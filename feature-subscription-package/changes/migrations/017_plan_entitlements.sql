-- Migration 017: default operational core + tiered inventory and reports.
-- Preserve pricing, subscriber history, and all tenant business data.
START TRANSACTION;
INSERT INTO plans (plan_code, plan_name, price, billing_cycle, max_employees, max_tables,
    max_menu_items, features_json, is_active)
SELECT 'STARTER', 'Starter', 9.00, 'MONTHLY', 15, 30, 200,
    JSON_OBJECT('qr_ordering', true, 'kds', true, 'waiter', true, 'pos_cash', true,
                'inventory', true, 'reports', false), 1
WHERE NOT EXISTS (SELECT 1 FROM plans WHERE plan_code = 'STARTER');

UPDATE plans SET features_json = JSON_SET(features_json, '$.qr_ordering', CAST('true' AS JSON),
    '$.kds', CAST('true' AS JSON), '$.waiter', CAST('true' AS JSON), '$.pos_cash', CAST('true' AS JSON),
    '$.inventory', CAST('false' AS JSON), '$.reports', CAST('false' AS JSON))
WHERE plan_code = 'FREE';
UPDATE plans SET features_json = JSON_SET(features_json, '$.qr_ordering', CAST('true' AS JSON),
    '$.kds', CAST('true' AS JSON), '$.waiter', CAST('true' AS JSON), '$.pos_cash', CAST('true' AS JSON),
    '$.inventory', CAST('true' AS JSON), '$.reports', CAST('false' AS JSON))
WHERE plan_code IN ('STARTER','STARTER_QA');
UPDATE plans SET features_json = JSON_SET(features_json, '$.qr_ordering', CAST('true' AS JSON),
    '$.kds', CAST('true' AS JSON), '$.waiter', CAST('true' AS JSON), '$.pos_cash', CAST('true' AS JSON),
    '$.inventory', CAST('true' AS JSON), '$.reports', CAST('true' AS JSON))
WHERE plan_code = 'PRO';

INSERT INTO schema_migrations (version, description)
VALUES ('017', 'Configure default subscription feature entitlements');
COMMIT;
