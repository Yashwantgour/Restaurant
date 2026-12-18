# Environment Configuration

Never commit real secrets. Commit `.env.example` with placeholder values
only.

## Backend example

``` text
APP_ENV=development
APP_PORT=8080
APP_HOST=0.0.0.0

DB_HOST=127.0.0.1
DB_PORT=3306
DB_NAME=restaurant_saas
DB_USER=restaurant_app
DB_PASSWORD=

JWT_ACCESS_SECRET=
JWT_REFRESH_SECRET=
ACCESS_TOKEN_TTL_MINUTES=15
REFRESH_TOKEN_TTL_DAYS=30

FRONTEND_BASE_URL=http://localhost:5173
CORS_ALLOWED_ORIGINS=http://localhost:5173

EMAIL_PROVIDER_API_KEY=
EMAIL_FROM_ADDRESS=

PAYMENT_PROVIDER=
PAYMENT_KEY_ID=
PAYMENT_KEY_SECRET=
PAYMENT_WEBHOOK_SECRET=

LOG_LEVEL=info
```

## Frontend example

Only public values may be exposed:

``` text
VITE_API_BASE_URL=http://localhost:8080/api/v1
```

## Rules

-   Keep `.env` out of Git.
-   Use separate development, test and production credentials.
-   Rotate exposed secrets.
-   Restrict database network access.
-   Never print environment values in logs.
-   Use a secret manager in production.
-   Never put DB passwords, JWT signing keys, email secrets or payment
    secrets in frontend variables.
