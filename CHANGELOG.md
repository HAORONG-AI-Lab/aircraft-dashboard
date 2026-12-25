# Changelog

All notable changes to this project are documented here.
Format based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versioning follows [SemVer](https://semver.org/).

## [0.1.0] - 2026-12-25

First tagged release. Verified on Raspberry Pi 4B (OpenWrt 25.12.7, `https://192.168.1.1:3000`).

### Added
- **Backend services**
  - `mqtt-uci-server` (C++23): single writer of `/etc/config/*` with atomic write, timestamped backup, whitelisted `reload_config` (`system`, `network`, `wireless`, `firewall`, `dhcp`) and an escape-safe JSON command parser.
  - `dashboard-server` (Rust, Axum 0.8): REST + WebSocket gateway, SQLite/Argon2/JWT auth, native Rustls HTTPS/WSS, system telemetry, built-in A429 fallback simulator.
  - `a429-core` / `a429-sim` (Rust): ARINC 429 32-bit BNR codec and 10Hz flight simulator over MQTT.
- **Event-driven UCI flow**: `aircraft/uci/cmd` → `state` (retained) + `ack/{req_id}`, surfaced to clients as `uci_updated` / `uci_ack` WebSocket events.
- **Frontend** (Tauri v2, React 19, Tailwind v4): Overview, A429 PFD (60fps canvas, colour-coded bit-field inspector, live track), Cabin lights & climate, Music, Bluetooth, Network, UCI & MQTT console, Design System; light/dark theme.
- **Type contract**: Rust types exported via `ts-rs` to `app/src/generated/`, locked to Zod schemas.
- **Tooling**: `scripts/ci.sh` (supports `--json`, per-step logs in `.ci-logs/`), GitHub Actions CI, OpenWrt cross-build/deploy scripts, `AGENTS.md` architecture rules.

### Security
- JWT required on all mutating endpoints and sensitive UCI reads.
- WebSocket lag handling to avoid silent stream stalls.
- TLS keys and runtime data excluded from version control.

### Known Limitations
- `dashboard-server` still has a local-disk UCI fallback (intended for non-OpenWrt dev only).
- Music and Bluetooth pages are UI previews backed by local state.
- Cabin packages (`lights`, `ac`, `music`) are not seeded on the Pi by default.
- Mosquitto allows anonymous connections on LAN `:1883`.
- Default `JWT_SECRET` must be overridden for any non-dev deployment.

[0.1.0]: https://github.com/li000592/aircraft-dashboard/releases/tag/v0.1.0
