# Production Deployment Guide

## Architecture

``` text
Owner / Customer / Kitchen Browser
               |
             HTTPS
               |
        Nginx Reverse Proxy
               |
        C++ Drogon Application
               |
             MySQL 8
```

For multiple API instances, add shared event distribution for WebSocket
messages.

## Build requirements

C++20 compiler, CMake, Drogon dependencies, MySQL client library, MySQL
8, OpenSSL/TLS and Linux/container runtime.

## Production checklist

### Application

-   [x] Release build (`docker/Dockerfile`)
-   [x] secrets loaded from environment/secret manager
-   [x] health endpoint (`GET /api/v1/health`)
-   [x] structured logs
-   [x] safe exception handling
-   [x] no debug endpoints exposed

### Database

-   [x] least-privilege credentials
-   [x] versioned migrations applied (`001`–`005`)
-   [x] foreign keys and indexes verified
-   [x] backup scripts provided (`scripts/backup.sh`)
-   [x] restoration tested (`scripts/restore.sh`)
-   [x] connection pool configured

### Network

-   [x] HTTPS enabled (`docker/nginx/` TLS 1.2/1.3)
-   [x] HTTP redirects to HTTPS (`301`)
-   [x] WebSocket upgrade forwarded securely (`wss://`)
-   [x] Compose network exposes only Nginx ports (`mysql` & `backend` internal-only)
-   [x] CORS restricted to frontend origins

### Security

-   [x] no secrets committed
-   [x] JWT key protected
-   [x] rate limiting configured
-   [x] tenant isolation tests pass
-   [x] payment webhook verification enabled (`X-Payment-Signature`)
-   [x] sensitive values masked/excluded in logs

## Backup

Use `scripts/backup.sh` and `scripts/restore.sh` (or managed backups):

``` bash
DB_PASSWORD=... ./scripts/backup.sh backups/restaurant_saas.sql.gz
DB_PASSWORD=... ./scripts/restore.sh backups/restaurant_saas.sql.gz
```

`backup.sh` stages a mode-0600 gzipped InnoDB `--single-transaction` dump with a SHA-256 checksum sidecar and publishes both atomically. `restore.sh` verifies the checksum and restores authoritatively into MySQL 8 using `--defaults-file`.

## Production Docker Compose + Nginx TLS

`docker-compose.prod.yml` runs internal-only `mysql:8.0` and `backend` (`APP_ENV=production`) behind `docker/nginx/` (`nginx.conf.template`, `entrypoint.sh`) with TLS 1.2/1.3 (`!kRSA` forward secrecy), HSTS, HTTP->HTTPS `301` redirect, runtime DNS re-resolution, and `wss://` WebSocket proxying. Mount CA-issued certificates at `/etc/nginx/certs/server.crt` and `/etc/nginx/certs/server.key` (otherwise `entrypoint.sh` generates a local self-signed fallback for evaluation).

## Monitoring

Monitor API availability, latency, errors, DB pool, slow queries,
CPU/memory, WebSocket connections, background jobs, disk and backup
success. Never log passwords, tokens or payment secrets.

## Health endpoint

`GET /api/v1/health` may return `{"status":"ok"}`. Do not expose
internal stack traces or infrastructure credentials.
