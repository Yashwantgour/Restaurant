#!/usr/bin/env bash
set -euo pipefail

# Idempotently apply all SQL migrations in numerical order against a running MySQL 8 instance.
DB_HOST="${DB_HOST:-127.0.0.1}"
DB_PORT="${DB_PORT:-3306}"
DB_NAME="${DB_NAME:-restaurant_saas}"
DB_USER="${DB_USER:-restaurant_app}"
DB_PASSWORD="${DB_PASSWORD:-change_me_local_dev}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MIGRATIONS_DIR="${SCRIPT_DIR}/../migrations"

for file in "${MIGRATIONS_DIR}"/*.sql; do
    echo "Applying migration: $(basename "${file}")"
    MYSQL_PWD="${DB_PASSWORD}" mysql \
        --host="${DB_HOST}" \
        --port="${DB_PORT}" \
        --user="${DB_USER}" \
        --default-character-set=utf8mb4 \
        "${DB_NAME}" < "${file}"
done

echo "All migrations applied successfully."
