#!/usr/bin/env bash
set -euo pipefail

# Creates an atomic, mode-0600 compressed InnoDB SQL backup + SHA-256 checksum.
DB_HOST="${DB_HOST:-127.0.0.1}"
DB_PORT="${DB_PORT:-3306}"
DB_NAME="${DB_NAME:-restaurant_saas}"
DB_USER="${DB_USER:-restaurant_app}"
DB_PASSWORD="${DB_PASSWORD:?DB_PASSWORD must be set}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BACKUP_DIR="${BACKUP_DIR:-${SCRIPT_DIR}/../backups}"
install -d -m 700 "${BACKUP_DIR}"

OUT_FILE="${1:-${BACKUP_DIR}/${DB_NAME}_$(date -u +%Y%m%dT%H%M%SZ).sql.gz}"
OUT_DIR="$(dirname "${OUT_FILE}")"
install -d -m 700 "${OUT_DIR}"

quote_mycnf() {
    local v="$1"
    v="${v//\\/\\\\}"
    v="${v//\"/\\\"}"
    printf '"%s"' "${v}"
}

MY_CNF="$(mktemp)"
TMP_SQL="$(mktemp)"
STAGE_GZ="$(umask 077 && mktemp "${OUT_DIR}/.stage_backup.XXXXXX")"
STAGE_SUM="$(umask 077 && mktemp "${OUT_DIR}/.stage_sum.XXXXXX")"
trap 'rm -f "${MY_CNF}" "${TMP_SQL}" "${STAGE_GZ}" "${STAGE_SUM}"' EXIT
chmod 600 "${MY_CNF}" "${TMP_SQL}" "${STAGE_GZ}" "${STAGE_SUM}"

{
    echo "[client]"
    echo "host=$(quote_mycnf "${DB_HOST}")"
    echo "port=$(quote_mycnf "${DB_PORT}")"
    echo "user=$(quote_mycnf "${DB_USER}")"
    echo "password=$(quote_mycnf "${DB_PASSWORD}")"
} > "${MY_CNF}"

MYSQL_TEST_LOGIN_FILE=/dev/null mysqldump \
    --defaults-file="${MY_CNF}" \
    --host="${DB_HOST}" \
    --port="${DB_PORT}" \
    --user="${DB_USER}" \
    --single-transaction \
    --routines \
    --triggers \
    --set-gtid-purged=OFF \
    --default-character-set=utf8mb4 \
    "${DB_NAME}" > "${TMP_SQL}"

if [[ ! -s "${TMP_SQL}" ]]; then
    echo "Backup failed: generated SQL dump is empty" >&2
    exit 1
fi

gzip -c "${TMP_SQL}" > "${STAGE_GZ}"
chmod 600 "${STAGE_GZ}"

HASH_HEX="$(sha256sum "${STAGE_GZ}" | awk '{print $1}')"
printf '%s  %s\n' "${HASH_HEX}" "$(basename "${OUT_FILE}")" > "${STAGE_SUM}"
chmod 600 "${STAGE_SUM}"

mv -f "${STAGE_GZ}" "${OUT_FILE}"
mv -f "${STAGE_SUM}" "${OUT_FILE}.sha256"

echo "Backup created: ${OUT_FILE}"
echo "Checksum written: ${OUT_FILE}.sha256"
