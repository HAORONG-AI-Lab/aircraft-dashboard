use crate::auth::{AuthService, AuthUser};
use crate::models::{
    CreateUciSectionRequest, CreateUserRequest, LoginRequest, LoginResponse, MqttLogEntry,
    MqttPublishRequest, SystemStats, UpdateUciRequest, UserInfo, UserRole, WsEvent,
};
use crate::telemetry::collect_system_stats;
use a429_core::{A429Command, A429Frame, FlightSimulator};
use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{Path, Query, State};
use axum::http::{HeaderMap, HeaderValue, Method, StatusCode, header};
use axum::response::IntoResponse;
use axum::routing::{delete, get, patch, post};
use axum::{Json, Router};
use futures_util::{SinkExt, StreamExt};
use indexmap::IndexMap;
use rumqttc::{AsyncClient, QoS};
use serde::Deserialize;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::{SystemTime, UNIX_EPOCH};
use tokio::sync::{Mutex, RwLock, broadcast};
use tower_http::cors::{AllowOrigin, CorsLayer};
use tower_http::services::{ServeDir, ServeFile};
use uci_core::UciManager;

#[derive(Clone)]
pub struct AppState {
    pub auth: AuthService,
    pub uci: UciManager,
    pub mqtt: AsyncClient,
    pub mqtt_connected: Arc<AtomicBool>,
    pub services_health: Arc<RwLock<IndexMap<String, String>>>,
    pub latest_a429: Arc<RwLock<Option<A429Frame>>>,
    pub local_sim: Arc<Mutex<FlightSimulator>>,
    pub ws_tx: broadcast::Sender<WsEvent>,
    pub openwrt_mode: bool,
}

impl axum::extract::FromRef<AppState> for AuthService {
    fn from_ref(state: &AppState) -> Self {
        state.auth.clone()
    }
}

pub fn build_router(state: AppState, static_dir: Option<String>) -> Router {
    let api = Router::new()
        .route("/health", get(health))
        .route("/system/stats", get(system_stats))
        .route("/auth/login", post(login))
        .route("/auth/me", get(me))
        .route("/users", get(list_users).post(create_user))
        .route("/users/{id}", delete(delete_user))
        .route("/uci", get(list_uci))
        .route("/uci/{pkg}", get(get_uci_pkg).post(create_uci_section))
        .route(
            "/uci/{pkg}/{section}",
            patch(update_uci_section).delete(delete_uci_section),
        )
        .route("/a429/latest", get(get_latest_a429))
        .route("/a429/control", post(control_a429))
        .route("/mqtt/publish", post(publish_mqtt));

    let cors = CorsLayer::new()
        .allow_origin(AllowOrigin::predicate(|origin: &HeaderValue, _| {
            origin.to_str().ok().is_some_and(|o| {
                o.starts_with("http://localhost:")
                    || o.starts_with("http://127.0.0.1:")
                    || o.starts_with("https://192.168.")
                    || o.starts_with("http://192.168.")
                    || o == "tauri://localhost"
                    || o == "https://tauri.localhost"
                    || o == "http://tauri.localhost"
            })
        }))
        .allow_methods([
            Method::GET,
            Method::POST,
            Method::PATCH,
            Method::DELETE,
            Method::OPTIONS,
        ])
        .allow_headers([header::AUTHORIZATION, header::CONTENT_TYPE]);

    let mut router = Router::new()
        .nest("/api", api)
        .route("/ws", get(ws_handler))
        .layer(cors)
        .with_state(state);

    if let Some(dir) = static_dir {
        let index = format!("{dir}/index.html");
        let serve = ServeDir::new(dir).not_found_service(ServeFile::new(index));
        router = router.fallback_service(serve);
    }

    router
}

async fn health(State(state): State<AppState>) -> Json<serde_json::Value> {
    let services = state.services_health.read().await.clone();
    Json(serde_json::json!({
        "status": "ok",
        "service": "dashboard-server",
        "openwrt_mode": state.openwrt_mode,
        "mqtt_connected": state.mqtt_connected.load(Ordering::Relaxed),
        "services": services,
    }))
}

async fn system_stats(State(state): State<AppState>) -> Json<SystemStats> {
    let services = state.services_health.read().await.clone();
    let mqtt_ok = state.mqtt_connected.load(Ordering::Relaxed);
    Json(collect_system_stats(state.openwrt_mode, mqtt_ok, services))
}

async fn login(
    State(state): State<AppState>,
    Json(req): Json<LoginRequest>,
) -> Result<Json<LoginResponse>, (StatusCode, &'static str)> {
    let (token, user) = state
        .auth
        .authenticate(&req.username, &req.password)
        .await
        .ok_or((StatusCode::UNAUTHORIZED, "invalid credentials"))?;
    Ok(Json(LoginResponse { token, user }))
}

async fn me(AuthUser(claims): AuthUser) -> Json<serde_json::Value> {
    Json(serde_json::json!({
        "id": claims.uid,
        "username": claims.sub,
        "role": claims.role,
    }))
}

async fn list_users(
    State(state): State<AppState>,
    AuthUser(_): AuthUser,
) -> Result<Json<Vec<UserInfo>>, (StatusCode, String)> {
    let users = state
        .auth
        .list_users()
        .await
        .map_err(|e| (StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
    Ok(Json(users))
}

async fn create_user(
    State(state): State<AppState>,
    AuthUser(claims): AuthUser,
    Json(req): Json<CreateUserRequest>,
) -> Result<(StatusCode, Json<UserInfo>), (StatusCode, String)> {
    if !matches!(
        UserRole::from_str(&claims.role),
        UserRole::Admin | UserRole::Engineer
    ) {
        return Err((
            StatusCode::FORBIDDEN,
            "engineer or admin role required".into(),
        ));
    }
    let user = state
        .auth
        .create_user(&req.username, &req.password, req.role)
        .await
        .map_err(|e| (StatusCode::BAD_REQUEST, e.to_string()))?;
    Ok((StatusCode::CREATED, Json(user)))
}

async fn delete_user(
    State(state): State<AppState>,
    AuthUser(claims): AuthUser,
    Path(id): Path<i64>,
) -> Result<StatusCode, (StatusCode, String)> {
    if !matches!(
        UserRole::from_str(&claims.role),
        UserRole::Admin | UserRole::Engineer
    ) {
        return Err((
            StatusCode::FORBIDDEN,
            "engineer or admin role required".into(),
        ));
    }
    let deleted = state
        .auth
        .delete_user(id)
        .await
        .map_err(|e| (StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
    if deleted {
        Ok(StatusCode::NO_CONTENT)
    } else {
        Err((StatusCode::NOT_FOUND, "user not found".into()))
    }
}

fn is_public_uci_pkg(pkg: &str) -> bool {
    matches!(pkg, "lights" | "ac" | "music")
}

fn has_valid_bearer(headers: &HeaderMap, auth: &AuthService) -> bool {
    headers
        .get(header::AUTHORIZATION)
        .and_then(|v| v.to_str().ok())
        .and_then(|v| v.strip_prefix("Bearer "))
        .and_then(|t| auth.verify_token(t))
        .is_some()
}

async fn list_uci(
    State(state): State<AppState>,
    headers: HeaderMap,
) -> Result<Json<IndexMap<String, uci_core::UciPackage>>, (StatusCode, String)> {
    let authed = has_valid_bearer(&headers, &state.auth);
    let mut all = state
        .uci
        .load_all()
        .map_err(|e| (StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
    if !authed {
        all.retain(|pkg, _| is_public_uci_pkg(pkg));
    }
    Ok(Json(all))
}

async fn get_uci_pkg(
    State(state): State<AppState>,
    headers: HeaderMap,
    Path(pkg): Path<String>,
) -> Result<Json<uci_core::UciPackage>, (StatusCode, &'static str)> {
    if !is_public_uci_pkg(&pkg) && !has_valid_bearer(&headers, &state.auth) {
        return Err((
            StatusCode::UNAUTHORIZED,
            "authentication required for system UCI package",
        ));
    }
    let p = state
        .uci
        .load_package(&pkg)
        .map_err(|_| (StatusCode::NOT_FOUND, "UCI package not found"))?;
    Ok(Json(p))
}

async fn update_uci_section(
    State(state): State<AppState>,
    AuthUser(claims): AuthUser,
    Path((pkg, section)): Path<(String, String)>,
    Json(req): Json<UpdateUciRequest>,
) -> Result<(StatusCode, Json<serde_json::Value>), (StatusCode, String)> {
    // Single Writer: when MQTT is connected, delegate all file writes + backup + reload to mqtt-uci-cpp
    if state.mqtt_connected.load(Ordering::Relaxed) {
        let req_id = uuid::Uuid::new_v4().to_string();
        let mut cmd = serde_json::json!({
            "req_id": req_id,
            "op": "set",
            "actor": claims.sub,
            "options": req.options,
        });
        if let Some(lists) = &req.lists {
            cmd["lists"] = serde_json::to_value(lists)
                .map_err(|e| (StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
        }
        let cmd_payload = serde_json::to_vec(&cmd)
            .map_err(|e| (StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
        state
            .mqtt
            .publish(
                format!("aircraft/uci/cmd/{pkg}/{section}"),
                QoS::AtLeastOnce,
                false,
                cmd_payload,
            )
            .await
            .map_err(|e| (StatusCode::BAD_GATEWAY, e.to_string()))?;
        return Ok((
            StatusCode::ACCEPTED,
            Json(serde_json::json!({
                "req_id": req_id,
                "pkg": pkg,
                "section": section,
                "status": "accepted",
            })),
        ));
    }

    if state.openwrt_mode {
        return Err((
            StatusCode::SERVICE_UNAVAILABLE,
            "MQTT broker disconnected; refusing direct UCI write in OpenWrt mode".into(),
        ));
    }

    // Local dev fallback (no MQTT broker and !openwrt_mode)
    let updated = state
        .uci
        .update_section(&pkg, &section, req.options.clone(), req.lists)
        .map_err(|e| (StatusCode::BAD_REQUEST, e.to_string()))?;

    if let Ok(full_pkg) = state.uci.load_package(&pkg) {
        let _ = state.ws_tx.send(WsEvent::UciUpdated(full_pkg));
    }
    Ok((
        StatusCode::OK,
        Json(serde_json::to_value(updated).unwrap_or_default()),
    ))
}

async fn create_uci_section(
    State(state): State<AppState>,
    AuthUser(claims): AuthUser,
    Path(pkg): Path<String>,
    Json(req): Json<CreateUciSectionRequest>,
) -> Result<(StatusCode, Json<serde_json::Value>), (StatusCode, String)> {
    // Single Writer: delegate creation to mqtt-uci-cpp when MQTT is connected
    if state.mqtt_connected.load(Ordering::Relaxed) {
        let req_id = uuid::Uuid::new_v4().to_string();
        let cmd_payload = serde_json::to_vec(&serde_json::json!({
            "req_id": req_id,
            "op": "create",
            "actor": claims.sub,
            "section_type": req.section_type,
            "name": req.name,
            "options": req.options,
            "lists": req.lists,
        }))
        .map_err(|e| (StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
        state
            .mqtt
            .publish(
                format!("aircraft/uci/cmd/{pkg}/_create"),
                QoS::AtLeastOnce,
                false,
                cmd_payload,
            )
            .await
            .map_err(|e| (StatusCode::BAD_GATEWAY, e.to_string()))?;
        return Ok((
            StatusCode::ACCEPTED,
            Json(serde_json::json!({
                "req_id": req_id,
                "pkg": pkg,
                "status": "accepted",
            })),
        ));
    }

    if state.openwrt_mode {
        return Err((
            StatusCode::SERVICE_UNAVAILABLE,
            "MQTT broker disconnected; refusing direct UCI write in OpenWrt mode".into(),
        ));
    }

    let created = state
        .uci
        .add_section(&pkg, req.section_type, req.name, req.options, req.lists)
        .map_err(|e| (StatusCode::BAD_REQUEST, e.to_string()))?;

    if let Ok(full_pkg) = state.uci.load_package(&pkg) {
        let _ = state.ws_tx.send(WsEvent::UciUpdated(full_pkg));
    }
    Ok((
        StatusCode::CREATED,
        Json(serde_json::to_value(created).unwrap_or_default()),
    ))
}

async fn delete_uci_section(
    State(state): State<AppState>,
    AuthUser(claims): AuthUser,
    Path((pkg, section)): Path<(String, String)>,
) -> Result<(StatusCode, Json<serde_json::Value>), (StatusCode, String)> {
    // Single Writer: delegate deletion to mqtt-uci-cpp when MQTT is connected
    if state.mqtt_connected.load(Ordering::Relaxed) {
        let req_id = uuid::Uuid::new_v4().to_string();
        let cmd_payload = serde_json::to_vec(&serde_json::json!({
            "req_id": req_id,
            "op": "delete",
            "actor": claims.sub,
            "section_id": section,
        }))
        .map_err(|e| (StatusCode::INTERNAL_SERVER_ERROR, e.to_string()))?;
        state
            .mqtt
            .publish(
                format!("aircraft/uci/cmd/{pkg}/{section}"),
                QoS::AtLeastOnce,
                false,
                cmd_payload,
            )
            .await
            .map_err(|e| (StatusCode::BAD_GATEWAY, e.to_string()))?;
        return Ok((
            StatusCode::ACCEPTED,
            Json(serde_json::json!({
                "req_id": req_id,
                "pkg": pkg,
                "section": section,
                "status": "accepted",
            })),
        ));
    }

    if state.openwrt_mode {
        return Err((
            StatusCode::SERVICE_UNAVAILABLE,
            "MQTT broker disconnected; refusing direct UCI write in OpenWrt mode".into(),
        ));
    }

    state
        .uci
        .delete_section(&pkg, &section)
        .map_err(|e| (StatusCode::NOT_FOUND, e.to_string()))?;
    if let Ok(full_pkg) = state.uci.load_package(&pkg) {
        let _ = state.ws_tx.send(WsEvent::UciUpdated(full_pkg));
    }
    Ok((
        StatusCode::OK,
        Json(serde_json::json!({
            "pkg": pkg,
            "section": section,
            "deleted": true,
        })),
    ))
}

async fn get_latest_a429(State(state): State<AppState>) -> Json<Option<A429Frame>> {
    Json(state.latest_a429.read().await.clone())
}

async fn control_a429(
    State(state): State<AppState>,
    AuthUser(_): AuthUser,
    Json(cmd): Json<A429Command>,
) -> StatusCode {
    state.local_sim.lock().await.apply_command(cmd.clone());
    if state.mqtt_connected.load(Ordering::Relaxed) {
        if let Ok(payload) = serde_json::to_vec(&cmd) {
            let _ = state
                .mqtt
                .publish("aircraft/a429/cmd", QoS::AtLeastOnce, false, payload)
                .await;
        }
    }
    StatusCode::ACCEPTED
}

async fn publish_mqtt(
    State(state): State<AppState>,
    AuthUser(_): AuthUser,
    Json(req): Json<MqttPublishRequest>,
) -> StatusCode {
    let now_ms = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as u64)
        .unwrap_or(0);
    if state.mqtt_connected.load(Ordering::Relaxed) {
        let _ = state
            .mqtt
            .publish(req.topic, QoS::AtLeastOnce, req.retain, req.payload)
            .await;
    } else {
        let _ = state.ws_tx.send(WsEvent::MqttMessage(MqttLogEntry {
            topic: req.topic,
            payload: req.payload,
            timestamp_ms: now_ms,
        }));
    }
    StatusCode::ACCEPTED
}

#[derive(Deserialize)]
struct WsQuery {
    token: Option<String>,
}

async fn ws_handler(
    ws: WebSocketUpgrade,
    Query(q): Query<WsQuery>,
    State(state): State<AppState>,
) -> impl IntoResponse {
    let is_authed = q
        .token
        .as_deref()
        .and_then(|t| state.auth.verify_token(t))
        .is_some();
    ws.on_upgrade(move |socket| handle_socket(socket, state, is_authed))
}

async fn handle_socket(socket: WebSocket, state: AppState, is_authed: bool) {
    let (mut sender, mut receiver) = socket.split();
    let mut rx = state.ws_tx.subscribe();

    // Send initial system stats snapshot immediately on connect
    let stats = collect_system_stats(
        state.openwrt_mode,
        state.mqtt_connected.load(Ordering::Relaxed),
        state.services_health.read().await.clone(),
    );
    if let Ok(txt) = serde_json::to_string(&WsEvent::SystemStats(stats)) {
        let _ = sender.send(Message::Text(txt.into())).await;
    }

    let send_task = tokio::spawn(async move {
        loop {
            match rx.recv().await {
                Ok(evt) => {
                    // Unauthenticated sockets only receive public read-only telemetry
                    if !is_authed
                        && matches!(
                            evt,
                            WsEvent::UciUpdated(_) | WsEvent::UciAck(_) | WsEvent::MqttMessage(_)
                        )
                    {
                        continue;
                    }
                    if let Ok(txt) = serde_json::to_string(&evt) {
                        if sender.send(Message::Text(txt.into())).await.is_err() {
                            break;
                        }
                    }
                }
                Err(broadcast::error::RecvError::Lagged(_)) => {
                    // Slow consumer fell behind — skip dropped frames instead of closing
                    continue;
                }
                Err(broadcast::error::RecvError::Closed) => break,
            }
        }
    });

    while let Some(Ok(msg)) = receiver.next().await {
        if matches!(msg, Message::Close(_)) {
            break;
        }
    }
    send_task.abort();
}
