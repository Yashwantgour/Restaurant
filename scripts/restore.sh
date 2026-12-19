#!/usr/bin/env bash
set -euo pipefail

# Verifies checksum (if present) and restores a .sql or .sql.gz backup into MySQL 8.
if [[ $# -lt 1 ]]; then
    echo "Usage: $0 <path-to-backup.sql.gz|backup.sql>" >&2
    exit 1
fi

BACKUP_FILE="$1"
if [[ ! -f "${BACKUP_FILE}" ]]; then
    echo "Backup file not found: ${BACKUP_FILE}" >&2
    exit 1
fi

DB_HOST="${DB_HOST:-127.0.0.1}"
DB_PORT="${DB_PORT:-3306}"
DB_NAME="${DB_NAME:-restaurant_saas}"
DB_USER="${DB_USER:-restaurant_app}"
DB_PASSWORD="${DB_PASSWORD:?DB_PASSWORD must be set}"

if [[ -f "${BACKUP_FILE}.sha256" ]]; then
    EXPECTED_HASH="$(awk '{print $1}' "${BACKUP_FILE}.sha256" | head -n 1)"
    ACTUAL_HASH="$(sha256sum "${BACKUP_FILE}" | awk '{print $1}')"
    if [[ -z "${EXPECTED_HASH}" || "${EXPECTED_HASH}" != "${ACTUAL_HASH}" ]]; then
        echo "Checksum verification failed for ${BACKUP_FILE}" >&2
        exit 1
    fi
    echo "$(basename "${BACKUP_FILE}"): OK"
fi

quote_mycnf() {
    local v="$1"
    v="${v//\\/\\\\}"
    v="${v//\"/\\\"}"
    printf '"%s"' "${v}"
}

MY_CNF="$(mktemp)"
trap 'rm -f "${MY_CNF}"' EXIT
chmod 600 "${MY_CNF}"

{
    echo "[client]"
    echo "host=$(quote_mycnf "${DB_HOST}")"
    echo "port=$(quote_mycnf "${DB_PORT}")"
    echo "user=$(quote_mycnf "${DB_USER}")"
    echo "password=$(quote_mycnf "${DB_PASSWORD}")"
} > "${MY_CNF}"

if [[ "${BACKUP_FILE}" == *.gz ]]; then
    gzip -dc "${BACKUP_FILE}" | MYSQL_TEST_LOGIN_FILE=/dev/null mysql \
        --defaults-file="${MY_CNF}" \
        --host="${DB_HOST}" \
        --port="${DB_PORT}" \
        --user="${DB_USER}" \
        --default-character-set=utf8mb4 \
        "${DB_NAME}"
else
    MYSQL_TEST_LOGIN_FILE=/dev/null mysql \
        --defaults-file="${MY_CNF}" \
        --host="${DB_HOST}" \
        --port="${DB_PORT}" \
        --user="${DB_USER}" \
        --default-character-set=utf8mb4 \
        "${DB_NAME}" < "${BACKUP_FILE}"
fi

echo "Restore completed into database '${DB_NAME}'."
