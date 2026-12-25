use a429_core::A429Frame;
use indexmap::IndexMap;
use serde::{Deserialize, Serialize};
use ts_rs::TS;
use uci_core::UciPackage;

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq, TS)]
#[serde(rename_all = "snake_case")]
#[ts(export, export_to = "../../../app/src/generated/")]
pub enum UserRole {
    Admin,
    Engineer,
    Maintainer,
    User,
}

impl UserRole {
    pub fn as_str(&self) -> &'static str {
        match self {
            Self::Admin => "admin",
            Self::Engineer => "engineer",
            Self::Maintainer => "maintainer",
            Self::User => "user",
        }
    }

    pub fn from_str(s: &str) -> Self {
        match s {
            "admin" => Self::Admin,
            "engineer" => Self::Engineer,
            "maintainer" => Self::Maintainer,
            _ => Self::User,
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct UserInfo {
    pub id: i64,
    pub username: String,
    pub role: UserRole,
    pub created_at: String,
}

#[derive(Debug, Clone, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct LoginRequest {
    pub username: String,
    pub password: String,
}

#[derive(Debug, Clone, Serialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct LoginResponse {
    pub token: String,
    pub user: UserInfo,
}

#[derive(Debug, Clone, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct CreateUserRequest {
    pub username: String,
    pub password: String,
    pub role: UserRole,
}

#[derive(Debug, Clone, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct UpdateUciRequest {
    #[serde(default)]
    pub options: IndexMap<String, String>,
    pub lists: Option<IndexMap<String, Vec<String>>>,
}

#[derive(Debug, Clone, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct CreateUciSectionRequest {
    pub section_type: String,
    pub name: Option<String>,
    #[serde(default)]
    pub options: IndexMap<String, String>,
    #[serde(default)]
    pub lists: IndexMap<String, Vec<String>>,
}

#[derive(Debug, Clone, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct MqttPublishRequest {
    pub topic: String,
    pub payload: String,
    #[serde(default)]
    pub retain: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct MqttLogEntry {
    pub topic: String,
    pub payload: String,
    pub timestamp_ms: u64,
}

#[derive(Debug, Clone, Serialize, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct SystemStats {
    pub hostname: String,
    pub platform: String,
    pub openwrt_mode: bool,
    pub cpu_temp_c: Option<f64>,
    pub load_1m: f64,
    pub mem_total_mb: u64,
    pub mem_used_mb: u64,
    pub uptime_secs: u64,
    pub mqtt_connected: bool,
    pub services: IndexMap<String, String>,
}

#[derive(Debug, Clone, Serialize, Deserialize, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct UciAck {
    pub req_id: String,
    pub pkg: String,
    pub ok: bool,
    #[serde(default)]
    pub error: Option<String>,
    #[serde(default)]
    pub version: Option<u64>,
}

#[derive(Debug, Clone, Serialize, Deserialize, TS)]
#[serde(tag = "type", content = "data", rename_all = "snake_case")]
#[ts(export, export_to = "../../../app/src/generated/")]
pub enum WsEvent {
    UciUpdated(UciPackage),
    UciAck(UciAck),
    A429Frame(A429Frame),
    SystemStats(SystemStats),
    MqttMessage(MqttLogEntry),
}
