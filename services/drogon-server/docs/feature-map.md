# Feature Map — Drogon C++20 Web Server

> C++20 Drogon API & WebSocket gateway contract map.

## Environment
- **Build & unit tests:** `cmake -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON && cmake --build build -j4 && ctest --test-dir build --output-on-failure`
- **E2E check:** `python3 scripts/e2e-check.py` (spins up temporary `mosquitto`, SQLite DB, and `drogon-dashboard-server`)
- **Base URL:** `http://127.0.0.1:3001` (`config.json`, dev) | `https://0.0.0.0:3000` (`config.prod.json`, TLS)
- **Auth:** `Authorization: Bearer <token>` via `api::AuthFilter` (`SessionStore` or `DROGON_API_TOKEN`)

## HTTP & WebSocket Endpoints
- `GET /api/health` — public service health check
- `GET /api/info` — public runtime metadata
- `GET /api/protected` — authenticated probe (`api::AuthFilter`)
- `POST /api/auth/register` — protected user creation (`api::AuthFilter`, SQLite + PBKDF2-HMAC-SHA256)
- `POST /api/auth/login` — username/password login returning session token
- `GET /api/auth/me` — current authenticated user (`api::AuthFilter`)
- `POST /api/auth/logout` — revoke session token (`api::AuthFilter`)
- `GET /api/v1/telemetry` — live MQTT telemetry snapshot (`503` until received)
- `GET /api/v1/topics` — allowlisted MQTT topic list & single-topic snapshot (`aircraft/a429/`, `aircraft/host/`, `aircraft/telemetry/`)
- `GET /api/logs` — list `.log` / `.log.gz.enc` bundles (`api::AuthFilter`)
- `GET /api/logs/{filename}` — download log bundle as attachment (`api::AuthFilter`, path-traversal guarded)
- `WS /ws` — authenticated WebSocket push for allowlisted MQTT topics (`?token=` or `Authorization` header)

## Shared Headers & Safety Boundaries
- `../aircraft-common-cpp/include/aircraft/topics.hpp` — shared MQTT topic constants and allowlist
- `mqtt/UciPublishValidator.h` — single-writer `aircraft/uci/cmd/{pkg}/{section}` validator (`retained=false`)
- `auth/AuthUtils.h` — constant-time token comparison
