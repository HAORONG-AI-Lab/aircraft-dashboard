# Aircraft Control Dashboard

> Real-time avionics telemetry, OpenWrt UCI configuration management, and cabin control system — engineered for **Raspberry Pi 4B (OpenWrt 25.12.7)** with **Rust 2024**, **C++23**, and **Tauri v2**.

![CI](https://github.com/li000592/aircraft-dashboard/actions/workflows/ci.yml/badge.svg)
![Rust](https://img.shields.io/badge/Rust-2024_Edition-orange?logo=rust)
![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C?logo=cplusplus)
![Tauri](https://img.shields.io/badge/Tauri-v2-24C8DB?logo=tauri)
![React](https://img.shields.io/badge/React-19-61DAFB?logo=react)
![OpenWrt](https://img.shields.io/badge/OpenWrt-25.12.7_ARM64-00B5E2)

---

## Architecture

The system follows an **event-driven single-writer** architecture designed for reliability on embedded hardware:

- **`mqtt-uci-server` (C++23)** is the **sole writer** of OpenWrt `/etc/config/*` (atomic temp-file + `rename`, timestamped backups, whitelisted `reload_config`).
- **`dashboard-server` (Rust Axum)** acts as an **API Gateway, Auth layer, and Read Model** — publishing UCI change commands over MQTT and streaming real-time updates to clients over HTTPS/WSS.
- **`a429-sim` (Rust)** generates ARINC 429 32-bit BNR words with odd parity at 10Hz. If it goes offline, `dashboard-server` automatically fails over to an embedded simulator after 2 seconds.
- **Tauri v2 / Web SPA** shares one React 19 + TypeScript codebase across macOS, Windows, iOS, Android, and browser clients.

```mermaid
flowchart LR
    UI["Tauri v2 / Web SPA\n(React 19 · Zustand · Zod)"]
    DS["dashboard-server\n(Rust Axum · SQLite · Rustls)"]
    MQ["Mosquitto Broker\n(TCP :1883)"]
    UCI["mqtt-uci-server\n(C++23 · Single Writer)"]
    SIM["a429-sim\n(Rust · 10Hz BNR)"]
    FS["OpenWrt /etc/config/*"]

    UI <-->|"HTTPS REST / WSS /ws"| DS
    DS -->|"cmd/{pkg}/{section}"| MQ
    MQ -->|"cmd/#"| UCI
    UCI -->|"atomic write + backup + reload"| FS
    UCI -->|"state/{pkg} (retained) + ack/{req_id}"| MQ
    MQ -->|"state/# · ack/# · health/*"| DS
    SIM -->|"aircraft/a429/frame (10Hz)"| MQ
    MQ -->|"a429/frame"| DS
```

---

## Highlights

- **Single-Writer UCI Event Flow**: Optimistic UI updates keyed by `req_id`, confirmed by `uci_updated` WebSocket snapshots, and rolled back automatically with toast feedback on `uci_ack` failure or timeout.
- **End-to-End Type Safety**: Rust types exported via `ts-rs` into `app/src/generated/` and structurally locked to runtime Zod schemas in `app/src/schemas.ts`.
- **60fps Avionics PFD**: Canvas Primary Flight Display with exponential damping over 10Hz telemetry, color-coded ARINC 429 32-bit word inspector (`P` / `SSM` / `Data` / `SDI` / `Label`), and live GPS flight track.
- **Security by Default**: Argon2 password hashing, JWT authentication on all mutating endpoints and sensitive OpenWrt config reads (`wireless`, `network`, `dhcp`, `firewall`, `system`), and native Rustls (`ring`) HTTPS/WSS.
- **Unified Light & Dark Cockpit Theme**: Material 3 tonal design system shared across all cards, controls, and the Canvas PFD.
- **AI-Friendly Local & Cloud CI**: GitHub Actions workflow plus `./scripts/ci.sh --json` with per-step logs under `.ci-logs/`.

---

## Design

The UI follows a Material 3 / Google Home tonal design language, with colour, radius and motion tokens defined as `--ds-*` CSS variables in [`app/src/index.css`](app/src/index.css) and shared by every component and the Canvas PFD.

- **Design source:** [Google Stitch project](https://stitch.google.com/projects/6382685148584383377)
- **Live component reference:** the *Design System* page inside the app

---

## Event Contract (MQTT)

| Topic | Direction | Retained | Purpose |
| --- | --- | --- | --- |
| `aircraft/uci/cmd/{pkg}/{section}` | Gateway → UCI Daemon | `false` | Mutate UCI (`set` / `create` / `delete`) with `req_id` |
| `aircraft/uci/state/{pkg}` | UCI Daemon → Subscribers | `true` | Full `UciPackage` snapshot |
| `aircraft/uci/ack/{req_id}` | UCI Daemon → Gateway | `false` | Command result (`ok`, `error?`, `version?`) |
| `aircraft/a429/frame` | Simulator → Subscribers | `false` | 10Hz ARINC 429 telemetry frame & 32-bit words |
| `aircraft/a429/cmd` | Gateway → Simulator | `false` | Flight phase control (`takeoff`..`approach`, pause/reset) |
| `aircraft/system/stats` | Gateway → Subscribers | `true` | Host telemetry (CPU temp, load, RAM, service mesh) |
| `aircraft/system/health/{service}` | Daemons (LWT) → Broker | `true` | Online/offline liveness status |

> **Note:** OpenWrt's `mosquitto-nossl` serves TCP `:1883` only (no `:9001` WebSocket). All browser and desktop traffic flows through `dashboard-server` (`https://192.168.1.1:3000` / `wss://192.168.1.1:3000/ws`).

---

## Split Repositories

- **Backend (this repo):** `li000592/aircraft-dashboard` — Rust (`dashboard-server`, `a429-sim`, `a429-core`, `uci-core`), C++23 (`mqtt-uci-server`), OpenWrt deploy scripts, and exported TypeScript contracts (`contracts/`).
- **Frontend / Tauri UI:** [`li000592/aircraft-dashboard-app`](https://github.com/li000592/aircraft-dashboard-app) — Tauri v2 + React 19 + TypeScript + Tailwind v4. Sync types via `./scripts/sync-contracts.sh`.

---

## Repository Layout

```text
.
├── contracts/                # Auto-generated TypeScript types (ts-rs) — do not hand-edit
├── crates/
│   ├── a429-core/            # ARINC 429 32-bit BNR codec & flight dynamics simulator
│   ├── a429-sim/             # Standalone 10Hz MQTT telemetry publisher daemon
│   ├── uci-core/             # Rust UCI parser & read model
│   └── dashboard-server/     # Axum HTTPS/WSS API gateway, SQLite/JWT auth, telemetry hub
├── services/
│   └── mqtt-uci-cpp/         # C++23 single-writer UCI daemon (libmosquitto)
├── deploy/
│   ├── dev.sh                # Local multi-service dev launcher
│   └── openwrt/              # ARM64 cross-compile, procd init scripts & deploy script
├── scripts/ci.sh             # Unified local CI runner (supports --json)
├── .github/workflows/ci.yml  # GitHub Actions CI (Rust, C++23, Frontend, Hygiene)
└── AGENTS.md                 # Shared architecture & ownership rules
```

---

## Quick Start (Local Development)

### Prerequisites
- Rust `1.86+` (`rustfmt`, `clippy`)
- CMake `3.20+`, C++23 compiler, and `libmosquitto` (`brew install mosquitto` on macOS)
- Node.js `22+` and `pnpm 10+`

### Run Locally
```bash
# 1. Run Rust tests & export ts-rs TypeScript types
cargo test --workspace

# 2. Build the C++23 single-writer UCI daemon
cmake -S services/mqtt-uci-cpp -B services/mqtt-uci-cpp/build -DCMAKE_BUILD_TYPE=Release
cmake --build services/mqtt-uci-cpp/build -j

# 3. Start all local services + frontend (HTTP/WS on http://127.0.0.1:3000)
./deploy/dev.sh
```

### Run CI Checks
```bash
./scripts/ci.sh              # Run all checks (Rust, C++23, Frontend)
./scripts/ci.sh --json       # Machine-readable JSON summary (logs in .ci-logs/)
./scripts/ci.sh rust         # fmt, clippy -D warnings, test, ts-rs drift
./scripts/ci.sh cpp          # C++23 build with -Werror
./scripts/ci.sh frontend     # tsc --noEmit, vite build, vp lint
```

---

## Deploy to Raspberry Pi 4B (OpenWrt 25.12.7)

Additional cross-compile tools on macOS: `zig`, `llvm` (`llvm-strip`), `cargo-zigbuild`, `rustup target add aarch64-unknown-linux-musl`, and optionally `mkcert` for trusted LAN HTTPS/WSS.

```bash
# Optional (one-time): generate trusted LAN TLS certificate outside the repo
mkdir -p ~/.config/aircraft-dashboard/tls
mkcert -install
mkcert \
  -cert-file ~/.config/aircraft-dashboard/tls/cert.pem \
  -key-file ~/.config/aircraft-dashboard/tls/key.pem \
  192.168.1.1 openwrt.lan openwrt.local localhost 127.0.0.1 ::1
chmod 600 ~/.config/aircraft-dashboard/tls/key.pem

# Cross-compile Rust + C++23 + SPA and deploy via SSH/scp -O
./deploy/openwrt/build-openwrt.sh && ./deploy/openwrt/deploy.sh root@192.168.1.1

# Verify deployment
curl -sf https://192.168.1.1:3000/api/health
```

Open **`https://192.168.1.1:3000`** in a browser or connect via the Tauri desktop app (`pnpm tauri:dev`).

---

## License

MIT
