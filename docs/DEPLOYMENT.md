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

-   [ ] Release build
-   [ ] secrets loaded from environment/secret manager
-   [ ] health endpoint
-   [ ] structured logs
-   [ ] safe exception handling
-   [ ] no debug endpoints exposed

### Database

-   [ ] least-privilege credentials
-   [ ] versioned migrations applied
-   [ ] foreign keys and indexes verified
-   [ ] automated backups enabled
-   [ ] restoration tested
-   [ ] connection pool configured

### Network

-   [ ] HTTPS enabled
-   [ ] HTTP redirects to HTTPS
-   [ ] WebSocket upgrade forwarded securely
-   [ ] firewall exposes only required ports
-   [ ] CORS restricted to frontend origins

### Security

-   [ ] no secrets committed
-   [ ] JWT key protected
-   [ ] rate limiting configured
-   [ ] tenant isolation tests pass
-   [ ] payment webhook verification enabled if applicable
-   [ ] sensitive values masked in logs

## Backup

Use managed backups or scheduled `mysqldump`/physical backups. Example:

``` bash
mysqldump --single-transaction -u BACKUP_USER -p restaurant_saas > restaurant_saas_backup.sql
```

Store backups separately and test restoration regularly.

## Monitoring

Monitor API availability, latency, errors, DB pool, slow queries,
CPU/memory, WebSocket connections, background jobs, disk and backup
success. Never log passwords, tokens or payment secrets.

## Health endpoint

`GET /api/v1/health` may return `{"status":"ok"}`. Do not expose
internal stack traces or infrastructure credentials.
