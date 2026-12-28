mod auth;
mod models;
mod routes;
mod telemetry;

use a429_core::{A429Frame, FlightSimulator};
use auth::AuthService;
use clap::Parser;
use indexmap::IndexMap;
use models::{MqttLogEntry, UciAck, WsEvent};
use routes::{AppState, build_router};
use rumqttc::{AsyncClient, Event, Incoming, LastWill, MqttOptions, QoS};
use sqlx::sqlite::{SqliteConnectOptions, SqlitePoolOptions};
use std::path::PathBuf;
use std::str::FromStr;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use telemetry::collect_system_stats;
use tokio::sync::{Mutex, RwLock, broadcast};
use tracing::{info, warn};
use uci_core::{UciManager, UciPackage};

#[derive(Parser, Debug)]
#[command(
    name = "dashboard-server",
    about = "Aircraft Dashboard Rust WebServer (Axum + SQLite + OpenWrt ubus + MQTT/WS)"
)]
struct Args {
    #[arg(long, env = "HOST", default_value = "0.0.0.0")]
    host: String,

    #[arg(long, env = "PORT", default_value_t = 3000)]
    port: u16,

    #[arg(
        long,
        env = "DATABASE_URL",
        default_value = "sqlite://data/db/dashboard.db"
    )]
    database_url: String,

    #[arg(
        long,
        env = "JWT_SECRET",
        default_value = "aircraft-dashboard-dev-secret-change-me"
    )]
    jwt_secret: String,

    #[arg(long, env = "UCI_DIR", default_value = "./data/uci")]
    uci_dir: PathBuf,

    #[arg(long, env = "UCI_BACKUP_DIR", default_value = "./data/uci_backup")]
    uci_backup_dir: PathBuf,

    #[arg(long, env = "LOGS_DIR", default_value = "./data/logs")]
    logs_dir: PathBuf,

    #[arg(long, env = "OPENWRT_MODE", default_value_t = false)]
    openwrt: bool,

    #[arg(long, env = "MQTT_HOST", default_value = "127.0.0.1")]
    mqtt_host: String,

    #[arg(long, env = "MQTT_PORT", default_value_t = 1883)]
    mqtt_port: u16,

    #[arg(long, env = "STATIC_DIR")]
    static_dir: Option<String>,

    #[arg(long, env = "TLS_CERT")]
    tls_cert: Option<PathBuf>,

    #[arg(long, env = "TLS_KEY")]
    tls_key: Option<PathBuf>,
}

#[tokio::main]
async fn main() -> anyhow::Result<()> {
    tracing_subscriber::fmt()
        .with_env_filter(
            tracing_subscriber::EnvFilter::try_from_default_env()
                .unwrap_or_else(|_| "dashboard_server=info,tower_http=info".into()),
        )
        .init();

    let args = Args::parse();

    if args.openwrt && args.jwt_secret == "aircraft-dashboard-dev-secret-change-me" {
        anyhow::bail!(
            "refusing to start in OpenWrt mode with the default JWT_SECRET; set JWT_SECRET"
        );
    }

    // Ensure SQLite parent dir exists
    if let Some(path) = args.database_url.strip_prefix("sqlite://") {
        if let Some(parent) = PathBuf::from(path).parent() {
            if !parent.as_os_str().is_empty() {
                std::fs::create_dir_all(parent)?;
            }
        }
    }

    let db_opts = SqliteConnectOptions::from_str(&args.database_url)?.create_if_missing(true);
    let pool = SqlitePoolOptions::new()
        .max_connections(5)
        .connect_with(db_opts)
        .await?;

    let auth = AuthService::new(pool, args.jwt_secret.clone());
    auth.init_db().await?;

    let uci = UciManager::new(&args.uci_dir, &args.uci_backup_dir, args.openwrt);

    let mut mqttoptions =
        MqttOptions::new("aircraft-dashboard-server", &args.mqtt_host, args.mqtt_port);
    mqttoptions.set_keep_alive(Duration::from_secs(30));
    mqttoptions.set_last_will(LastWill::new(
        "aircraft/system/health/dashboard-server",
        r#"{"service":"dashboard-server","status":"offline"}"#,
        QoS::AtLeastOnce,
        true,
    ));
    let (mqtt_client, mut eventloop) = AsyncClient::new(mqttoptions, 128);

    let (ws_tx, _) = broadcast::channel::<WsEvent>(256);
    let mqtt_connected = Arc::new(AtomicBool::new(false));
    let last_ext_a429_ms = Arc::new(AtomicU64::new(0));
    let latest_a429 = Arc::new(RwLock::new(None));
    let local_sim = Arc::new(Mutex::new(FlightSimulator::new()));
    let uci_state = Arc::new(RwLock::new(IndexMap::<String, UciPackage>::new()));
    let services_health = Arc::new(RwLock::new({
        let mut m = IndexMap::new();
        m.insert("dashboard-server".to_string(), "online".to_string());
        m.insert("mqtt-uci-cpp".to_string(), "unknown".to_string());
        m.insert("a429-sim".to_string(), "fallback".to_string());
        m
    }));

    // Background Task 1: MQTT subscriber -> WebSocket fan-out
    {
        let client = mqtt_client.clone();
        let connected = Arc::clone(&mqtt_connected);
        let ws_tx = ws_tx.clone();
        let latest = Arc::clone(&latest_a429);
        let ext_ts = Arc::clone(&last_ext_a429_ms);
        let health_map = Arc::clone(&services_health);
        let uci_state = Arc::clone(&uci_state);

        tokio::spawn(async move {
            loop {
                match eventloop.poll().await {
                    Ok(Event::Incoming(Incoming::ConnAck(_))) => {
                        connected.store(true, Ordering::Relaxed);
                        info!("Connected to MQTT broker");
                        let _ = client.subscribe("aircraft/#", QoS::AtMostOnce).await;
                        let _ = client
                            .subscribe("aircraft/uci/ack/#", QoS::AtLeastOnce)
                            .await;
                        let _ = client
                            .publish(
                                "aircraft/system/health/dashboard-server",
                                QoS::AtLeastOnce,
                                true,
                                r#"{"service":"dashboard-server","status":"online"}"#,
                            )
                            .await;
                    }
                    Ok(Event::Incoming(Incoming::Publish(p))) => {
                        let topic = p.topic;
                        let now_ms = SystemTime::now()
                            .duration_since(UNIX_EPOCH)
                            .map(|d| d.as_millis() as u64)
                            .unwrap_or(0);

                        if topic == "aircraft/a429/frame" {
                            if let Ok(frame) = serde_json::from_slice::<A429Frame>(&p.payload) {
                                ext_ts.store(now_ms, Ordering::Relaxed);
                                *latest.write().await = Some(frame.clone());
                                let _ = ws_tx.send(WsEvent::A429Frame(frame));
                                let mut hm = health_map.write().await;
                                if hm.get("a429-sim").map(|s| s.as_str()) != Some("online") {
                                    hm.insert("a429-sim".to_string(), "online".to_string());
                                }
                            }
                        } else if topic.starts_with("aircraft/uci/state/") {
                            if let Ok(pkg) = serde_json::from_slice::<UciPackage>(&p.payload) {
                                let mut map = uci_state.write().await;
                                let accept = map.get(&pkg.name).is_none_or(|cur| {
                                    pkg.version == 0 || pkg.version >= cur.version
                                });
                                if accept {
                                    map.insert(pkg.name.clone(), pkg.clone());
                                    drop(map);
                                    let _ = ws_tx.send(WsEvent::UciUpdated(pkg));
                                }
                            }
                        } else if topic.starts_with("aircraft/uci/ack/") {
                            if let Ok(ack) = serde_json::from_slice::<UciAck>(&p.payload) {
                                let _ = ws_tx.send(WsEvent::UciAck(ack));
                            }
                        } else if let Some(svc) = topic.strip_prefix("aircraft/system/health/") {
                            if let Ok(v) = serde_json::from_slice::<serde_json::Value>(&p.payload) {
                                if let Some(status) = v.get("status").and_then(|s| s.as_str()) {
                                    health_map
                                        .write()
                                        .await
                                        .insert(svc.to_string(), status.to_string());
                                }
                            }
                        }

                        if topic != "aircraft/a429/frame" {
                            let payload = String::from_utf8_lossy(&p.payload).into_owned();
                            let _ = ws_tx.send(WsEvent::MqttMessage(MqttLogEntry {
                                topic,
                                payload,
                                timestamp_ms: now_ms,
                            }));
                        }
                    }
                    Ok(_) => {}
                    Err(err) => {
                        if connected.swap(false, Ordering::Relaxed) {
                            warn!(%err, "Disconnected from MQTT broker");
                        }
                        tokio::time::sleep(Duration::from_secs(3)).await;
                    }
                }
            }
        });
    }

    // Background Task 2: Built-in A429 fallback when external `a429-sim` is not running
    {
        let sim = Arc::clone(&local_sim);
        let latest = Arc::clone(&latest_a429);
        let ext_ts = Arc::clone(&last_ext_a429_ms);
        let health_map = Arc::clone(&services_health);
        let ws_tx = ws_tx.clone();
        tokio::spawn(async move {
            let mut ticker = tokio::time::interval(Duration::from_millis(100));
            loop {
                ticker.tick().await;
                let now_ms = SystemTime::now()
                    .duration_since(UNIX_EPOCH)
                    .map(|d| d.as_millis() as u64)
                    .unwrap_or(0);
                let last_ext = ext_ts.load(Ordering::Relaxed);
                if now_ms.saturating_sub(last_ext) > 2000 {
                    let frame = sim.lock().await.step(0.1);
                    *latest.write().await = Some(frame.clone());
                    let _ = ws_tx.send(WsEvent::A429Frame(frame));
                    let mut hm = health_map.write().await;
                    if hm.get("a429-sim").map(|s| s.as_str()) == Some("online") {
                        hm.insert("a429-sim".to_string(), "fallback".to_string());
                    }
                }
            }
        });
    }

    // Background Task 3: Periodic OpenWrt / Pi 4B hardware telemetry broadcast (WS + MQTT)
    {
        let openwrt = args.openwrt;
        let connected = Arc::clone(&mqtt_connected);
        let mqtt_pub = mqtt_client.clone();
        let health_map = Arc::clone(&services_health);
        let ws_tx = ws_tx.clone();
        tokio::spawn(async move {
            let mut ticker = tokio::time::interval(Duration::from_secs(2));
            loop {
                ticker.tick().await;
                let is_mqtt_ok = connected.load(Ordering::Relaxed);
                let stats =
                    collect_system_stats(openwrt, is_mqtt_ok, health_map.read().await.clone());
                if is_mqtt_ok {
                    if let Ok(payload) = serde_json::to_vec(&stats) {
                        let _ = mqtt_pub
                            .publish("aircraft/system/stats", QoS::AtMostOnce, true, payload)
                            .await;
                    }
                }
                let _ = ws_tx.send(WsEvent::SystemStats(stats));
            }
        });
    }

    let state = AppState {
        auth,
        uci,
        uci_state,
        mqtt: mqtt_client,
        mqtt_connected,
        services_health,
        latest_a429,
        local_sim,
        ws_tx,
        openwrt_mode: args.openwrt,
        logs_dir: args.logs_dir,
    };

    let router = build_router(state, args.static_dir.clone());
    let addr = format!("{}:{}", args.host, args.port);
    match (args.tls_cert, args.tls_key) {
        (Some(cert), Some(key)) => {
            #[allow(deprecated)]
            let _ = rustls::crypto::ring::default_provider().install_default();
            let sock_addr: std::net::SocketAddr = addr.parse()?;
            let tls_config =
                axum_server::tls_rustls::RustlsConfig::from_pem_file(&cert, &key).await?;
            info!(%addr, openwrt = args.openwrt, tls = true, "Aircraft dashboard-server listening (HTTPS/WSS)");
            axum_server::bind_rustls(sock_addr, tls_config)
                .serve(router.into_make_service())
                .await?;
        }
        (None, None) => {
            let listener = tokio::net::TcpListener::bind(&addr).await?;
            info!(%addr, openwrt = args.openwrt, tls = false, "Aircraft dashboard-server listening (HTTP/WS)");
            axum::serve(listener, router).await?;
        }
        _ => {
            anyhow::bail!("Both --tls-cert and --tls-key must be provided to enable HTTPS");
        }
    }
    Ok(())
}
