#!/usr/bin/env bash
set -euo pipefail

# Applies pending SQL migrations in numerical order using schema_migrations tracking.
DB_HOST="${DB_HOST:-127.0.0.1}"
DB_PORT="${DB_PORT:-3306}"
DB_NAME="${DB_NAME:-restaurant_saas}"
DB_USER="${DB_USER:-restaurant_app}"
DB_PASSWORD="${DB_PASSWORD:-change_me_local_dev}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MIGRATIONS_DIR="${SCRIPT_DIR}/../migrations"

MY_CNF="$(mktemp)"
trap 'rm -f "${MY_CNF}"' EXIT
chmod 600 "${MY_CNF}"
cat > "${MY_CNF}" <<EOF
[client]
host=${DB_HOST}
port=${DB_PORT}
user=${DB_USER}
password=${DB_PASSWORD}
EOF

mysql_exec() {
    mysql --defaults-extra-file="${MY_CNF}" --default-character-set=utf8mb4 "$@"
}

has_migrations_table="$(mysql_exec -N -B "${DB_NAME}" -e \
    "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema='${DB_NAME}' AND table_name='schema_migrations';")"

for file in "${MIGRATIONS_DIR}"/*.sql; do
    base="$(basename "${file}")"
    version="${base%%_*}"

    if [[ "${has_migrations_table}" == "1" ]]; then
        applied="$(mysql_exec -N -B "${DB_NAME}" -e \
            "SELECT COUNT(*) FROM schema_migrations WHERE version='${version}';")"
        if [[ "${applied}" != "0" ]]; then
            echo "Skipping already applied migration: ${base}"
            continue
        fi
    fi

    echo "Applying migration: ${base}"
    mysql_exec "${DB_NAME}" < "${file}"
    has_migrations_table="1"
done

echo "Migrations up to date."
