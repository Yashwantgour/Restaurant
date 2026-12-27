-- Persistent account-level limits for short email password-reset codes.
SET NAMES utf8mb4;
SET time_zone = '+00:00';

CREATE TABLE IF NOT EXISTS password_reset_otps (
    user_id BIGINT UNSIGNED NOT NULL,
    otp_digest CHAR(64) NOT NULL,
    expires_at DATETIME(3) NOT NULL,
    attempts_left TINYINT UNSIGNED NOT NULL,
    last_sent_at DATETIME(3) NOT NULL,
    window_started_at DATETIME(3) NOT NULL,
    send_count TINYINT UNSIGNED NOT NULL,
    PRIMARY KEY (user_id),
    CONSTRAINT fk_password_reset_otps_user FOREIGN KEY (user_id) REFERENCES users(user_id) ON DELETE CASCADE,
    CONSTRAINT ck_password_reset_otp_attempts CHECK (attempts_left <= 5),
    CONSTRAINT ck_password_reset_otp_sends CHECK (send_count BETWEEN 1 AND 5)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT IGNORE INTO schema_migrations (version, description)
VALUES ('016', 'Email OTP password reset with account-level persistent limits');
