#!/bin/sh
set -eu

CERT_DIR="/etc/nginx/certs"
CERT_FILE="${CERT_DIR}/server.crt"
KEY_FILE="${CERT_DIR}/server.key"
TLS_CN="${TLS_SERVER_NAME:-localhost}"
PUB_HTTPS_PORT="${PUBLIC_HTTPS_PORT:-443}"

case "${PUB_HTTPS_PORT}" in
    ""|443)
        REDIRECT_SUFFIX=""
        ;;
    *[!0-9]*)
        echo "Invalid PUBLIC_HTTPS_PORT: ${PUB_HTTPS_PORT}" >&2
        exit 1
        ;;
    *)
        REDIRECT_SUFFIX=":${PUB_HTTPS_PORT}"
        ;;
esac

sed -e "s|__REDIRECT_PORT_SUFFIX__|${REDIRECT_SUFFIX}|g" \
    -e "s|__HTTPS_PORT__|${PUB_HTTPS_PORT}|g" \
    /etc/nginx/nginx.conf.template > /etc/nginx/nginx.conf

mkdir -p "${CERT_DIR}"

if [ ! -s "${CERT_FILE}" ] || [ ! -s "${KEY_FILE}" ]; then
    echo "Generating runtime self-signed TLS certificate for CN=${TLS_CN}..."
    openssl req -x509 -nodes -newkey rsa:2048 -days 365 \
        -keyout "${KEY_FILE}" \
        -out "${CERT_FILE}" \
        -subj "/CN=${TLS_CN}" \
        -addext "subjectAltName=DNS:${TLS_CN},DNS:localhost,IP:127.0.0.1"
    chmod 600 "${KEY_FILE}"
fi

exec nginx -g 'daemon off;'
