FROM drogonframework/drogon:latest AS builder

RUN apt-get update && apt-get install -y --no-install-recommends \
    libgtest-dev \
    libargon2-dev \
    libcurl4-openssl-dev \
    ninja-build \
    curl \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

COPY CMakeLists.txt ./
COPY docker/billing-grants.conf docker/billing-catalog.sql docker/billing-catalog.expected ./docker/
COPY include ./include
COPY src ./src
COPY tests ./tests

RUN cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
    && cmake --build build --parallel \
    && ctest --test-dir build --output-on-failure

FROM drogonframework/drogon:latest AS runtime

RUN apt-get update && apt-get install -y --no-install-recommends \
    curl \
    && rm -rf /var/lib/apt/lists/* \
    && groupadd --system appuser \
    && useradd --system --gid appuser --no-create-home appuser

WORKDIR /app

COPY --from=builder /app/build/restaurant_saas /app/restaurant_saas
COPY --from=builder /app/build/restaurant-bootstrap-admin /app/restaurant-bootstrap-admin
COPY frontend ./frontend
COPY templates ./templates
COPY .env.example /app/.env.example

RUN chown -R appuser:appuser /app
USER appuser

EXPOSE 8080

HEALTHCHECK --interval=30s --timeout=5s --start-period=5s --retries=3 \
    CMD curl -fsS http://127.0.0.1:8080/api/v1/health || exit 1

CMD ["/app/restaurant_saas"]
