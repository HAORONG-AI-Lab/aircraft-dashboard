use serde::{Deserialize, Serialize};
use ts_rs::TS;

/// Standard ARINC 429 Octal Labels used for Primary Flight Display
pub mod labels {
    pub const ALTITUDE: u8 = 0o203; // 131: Pressure Altitude (ft)
    pub const AIRSPEED: u8 = 0o206; // 134: Computed Airspeed (kt)
    pub const VERTICAL_SPEED: u8 = 0o212; // 138: Altitude Rate / VS (fpm)
    pub const TRUE_HEADING: u8 = 0o314; // 204: True Heading (deg)
    pub const PITCH_ANGLE: u8 = 0o324; // 212: Pitch Angle (deg)
    pub const ROLL_ANGLE: u8 = 0o325; // 213: Roll Angle (deg)
    pub const LATITUDE: u8 = 0o310; // 200: Present Position Latitude (deg)
    pub const LONGITUDE: u8 = 0o311; // 201: Present Position Longitude (deg)
    pub const GROUND_SPEED: u8 = 0o312; // 202: Ground Speed (kt)
}

#[derive(Debug, Clone, Copy, Serialize, Deserialize, PartialEq, Eq, TS)]
#[serde(rename_all = "snake_case")]
#[ts(export, export_to = "../../../app/src/generated/")]
pub enum FlightPhase {
    Takeoff,
    Climb,
    Cruise,
    Turn,
    Descent,
    Approach,
}

#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct FlightParameters {
    pub altitude: f64,       // feet (0 .. 45000)
    pub airspeed: f64,       // knots (0 .. 500)
    pub ground_speed: f64,   // knots
    pub vertical_speed: f64, // feet per minute (-6000 .. 6000)
    pub true_heading: f64,   // degrees (0 .. 360)
    pub pitch_angle: f64,    // degrees (-30 .. 30)
    pub roll_angle: f64,     // degrees (-60 .. 60)
    pub latitude: f64,       // degrees (-90 .. 90)
    pub longitude: f64,      // degrees (-180 .. 180)
    pub mach: f64,           // Mach number
    pub phase: FlightPhase,
    pub paused: bool,
    pub timestamp_ms: u64,
}

impl Default for FlightParameters {
    fn default() -> Self {
        Self {
            altitude: 35000.0,
            airspeed: 285.0,
            ground_speed: 455.0,
            vertical_speed: 0.0,
            true_heading: 270.0,
            pitch_angle: 2.2,
            roll_angle: 0.0,
            latitude: 37.6213,
            longitude: -122.3790,
            mach: 0.78,
            phase: FlightPhase::Cruise,
            paused: false,
            timestamp_ms: 0,
        }
    }
}

/// Decoded representation of a 32-bit ARINC 429 word
#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct Arinc429Word {
    pub name: String,
    pub label_octal: String,
    pub label: u8,
    pub sdi: u8,
    pub ssm: u8,
    pub parity_ok: bool,
    pub raw_word: u32,
    pub hex: String,
    pub binary: String,
    pub value: f64,
    pub unit: String,
}

impl Arinc429Word {
    pub fn from_raw(raw_word: u32) -> Self {
        let label = (raw_word & 0xFF) as u8;
        let sdi = ((raw_word >> 8) & 0x03) as u8;
        let ssm = ((raw_word >> 29) & 0x03) as u8;
        let parity_ok = raw_word.count_ones() % 2 == 1;
        Self {
            name: format!("LABEL_{label:03o}"),
            label_octal: format!("{label:03o}"),
            label,
            sdi,
            ssm,
            parity_ok,
            raw_word,
            hex: format!("0x{raw_word:08X}"),
            binary: format!("{raw_word:032b}"),
            value: 0.0,
            unit: String::new(),
        }
    }
}

/// Combined telemetry frame sent over MQTT/WebSocket at 10Hz
#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, TS)]
#[ts(export, export_to = "../../../app/src/generated/")]
pub struct A429Frame {
    pub flight: FlightParameters,
    pub words: Vec<Arinc429Word>,
}

/// Control commands accepted by `a429-sim`
#[derive(Debug, Clone, Serialize, Deserialize, PartialEq, Eq, TS)]
#[serde(tag = "action", rename_all = "snake_case")]
#[ts(export, export_to = "../../../app/src/generated/")]
pub enum A429Command {
    Pause,
    Resume,
    Reset,
    SetPhase { phase: FlightPhase },
}
