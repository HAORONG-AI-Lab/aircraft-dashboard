use crate::codec::encode_flight_words;
use crate::types::{A429Command, A429Frame, FlightParameters, FlightPhase};
use std::time::{SystemTime, UNIX_EPOCH};

/// Smooth deterministic flight dynamics simulator for ARINC 429 telemetry.
#[derive(Debug, Clone)]
pub struct FlightSimulator {
    state: FlightParameters,
    elapsed_sec: f64,
}

impl Default for FlightSimulator {
    fn default() -> Self {
        Self::new()
    }
}

impl FlightSimulator {
    pub fn new() -> Self {
        Self {
            state: FlightParameters::default(),
            elapsed_sec: 0.0,
        }
    }

    pub fn apply_command(&mut self, cmd: A429Command) {
        match cmd {
            A429Command::Pause => self.state.paused = true,
            A429Command::Resume => self.state.paused = false,
            A429Command::Reset => {
                self.state = FlightParameters::default();
                self.elapsed_sec = 0.0;
            }
            A429Command::SetPhase { phase } => {
                self.state.phase = phase;
                self.state.paused = false;
            }
        }
    }

    pub fn step(&mut self, dt_sec: f64) -> A429Frame {
        let now_ms = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_millis() as u64)
            .unwrap_or(0);
        self.state.timestamp_ms = now_ms;

        if !self.state.paused {
            self.elapsed_sec += dt_sec;
            let t = self.elapsed_sec;

            let (target_alt, target_spd, target_vs, target_pitch, target_roll, heading_rate) =
                match self.state.phase {
                    FlightPhase::Takeoff => (3500.0, 175.0, 2200.0, 14.0, 0.0, 0.0),
                    FlightPhase::Climb => (35000.0, 275.0, 1800.0, 8.5, 0.0, 0.4),
                    FlightPhase::Cruise => (
                        35000.0,
                        285.0,
                        (t * 0.25).sin() * 80.0,
                        2.0 + (t * 0.3).sin() * 0.6,
                        (t * 0.18).sin() * 2.5,
                        0.2 * (t * 0.1).sin(),
                    ),
                    FlightPhase::Turn => (
                        35000.0,
                        280.0,
                        0.0,
                        2.8,
                        22.0 * (t * 0.12).sin().signum(),
                        2.5 * (t * 0.12).sin().signum(),
                    ),
                    FlightPhase::Descent => (10000.0, 250.0, -1600.0, -3.5, 0.0, -0.3),
                    FlightPhase::Approach => (2500.0, 145.0, -700.0, 1.5, 0.0, 0.0),
                };

            let alpha = (dt_sec * 1.2).min(1.0);
            self.state.airspeed += (target_spd - self.state.airspeed) * alpha;
            self.state.vertical_speed += (target_vs - self.state.vertical_speed) * alpha;
            self.state.pitch_angle += (target_pitch - self.state.pitch_angle) * alpha;
            self.state.roll_angle += (target_roll - self.state.roll_angle) * alpha;

            self.state.altitude = (self.state.altitude
                + self.state.vertical_speed * (dt_sec / 60.0))
                .clamp(0.0, 45000.0);
            if matches!(self.state.phase, FlightPhase::Cruise | FlightPhase::Turn) {
                self.state.altitude += (target_alt - self.state.altitude) * 0.02;
            }

            self.state.true_heading =
                (self.state.true_heading + heading_rate * dt_sec).rem_euclid(360.0);
            self.state.ground_speed =
                (self.state.airspeed * (1.0 + self.state.altitude / 60000.0)).clamp(0.0, 620.0);
            self.state.mach = (self.state.ground_speed / 580.0).clamp(0.0, 0.95);

            // Advance great-circle approximation position
            let dist_nm = self.state.ground_speed * (dt_sec / 3600.0);
            let hdg_rad = self.state.true_heading.to_radians();
            let d_lat = (dist_nm * hdg_rad.cos()) / 60.0;
            let cos_lat = self.state.latitude.to_radians().cos().abs().max(0.1);
            let d_lon = (dist_nm * hdg_rad.sin()) / (60.0 * cos_lat);
            self.state.latitude = (self.state.latitude + d_lat).clamp(-85.0, 85.0);
            self.state.longitude =
                ((self.state.longitude + d_lon + 180.0).rem_euclid(360.0)) - 180.0;
        }

        let words = encode_flight_words(&self.state);
        A429Frame {
            flight: self.state.clone(),
            words,
        }
    }

    pub fn current(&self) -> FlightParameters {
        self.state.clone()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn simulator_advances_and_respects_pause() {
        let mut sim = FlightSimulator::new();
        let f1 = sim.step(0.1);
        let f2 = sim.step(0.1);
        assert_ne!(f1.flight.longitude, f2.flight.longitude);

        sim.apply_command(A429Command::Pause);
        let f3 = sim.step(0.1);
        let f4 = sim.step(0.1);
        assert_eq!(f3.flight.longitude, f4.flight.longitude);
        assert!(f4.flight.paused);
    }
}
