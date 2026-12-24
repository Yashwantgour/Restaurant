-- Existing payment records remain intact. Legacy ONLINE attempts have no account binding.
ALTER TABLE payments
    ADD COLUMN provider_account_id VARCHAR(120) CHARACTER SET ascii COLLATE ascii_bin NULL,
    ADD UNIQUE KEY uq_payments_provider_order (provider, provider_account_id, provider_order_id),
    ADD UNIQUE KEY uq_payments_provider_capture (provider, provider_account_id, provider_payment_id);

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('006', 'Bind online payment attempts and captures to a configured provider account');
