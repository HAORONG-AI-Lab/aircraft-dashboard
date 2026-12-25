use crate::types::{Arinc429Word, FlightParameters, labels};

/// Reverse 8 bits of the ARINC 429 label (ARINC 429 transmits label MSB-first in bits 1..8)
#[inline]
fn reverse_label(label: u8) -> u8 {
    label.reverse_bits()
}

/// Encode a signed BNR (Binary) value into a 32-bit ARINC 429 word with odd parity.
///
/// Layout (1-indexed bits):
/// - Bits 1..8   (shift 0):  Label (bit-reversed)
/// - Bits 9..10  (shift 8):  SDI (Source/Destination Identifier)
/// - Bits 11..28 (shift 10): 18-bit magnitude/two's-complement data
/// - Bit 29      (shift 28): Sign bit (1 = negative)
/// - Bits 30..31 (shift 29): SSM (3 = Normal Operation)
/// - Bit 32      (shift 31): Odd parity bit
pub fn encode_bnr_word(label: u8, sdi: u8, value: f64, resolution: f64, ssm: u8) -> u32 {
    let scaled = (value / resolution).round() as i32;
    let clamped = scaled.clamp(-(1 << 18) + 1, (1 << 18) - 1);
    let data_19 = (clamped as u32) & 0x7_FFFF; // 19-bit two's complement (bits 10..28)

    let mut word: u32 = 0;
    word |= u32::from(reverse_label(label));
    word |= (u32::from(sdi) & 0x03) << 8;
    word |= data_19 << 10;
    word |= (u32::from(ssm) & 0x03) << 29;

    // Ensure odd parity across all 32 bits
    if word.count_ones() % 2 == 0 {
        word |= 1 << 31;
    }
    word
}

/// Decode a 32-bit ARINC 429 BNR word back into (label, value, parity_ok).
pub fn decode_bnr_word(raw_word: u32, resolution: f64) -> (u8, f64, bool) {
    let parity_ok = raw_word.count_ones() % 2 == 1;
    let label = reverse_label((raw_word & 0xFF) as u8);
    let raw_19 = (raw_word >> 10) & 0x7_FFFF;

    // Sign-extend 19-bit two's complement to i32
    let signed = if (raw_19 & (1 << 18)) != 0 {
        (raw_19 | !0x7_FFFF) as i32
    } else {
        raw_19 as i32
    };

    (label, f64::from(signed) * resolution, parity_ok)
}

fn make_word(name: &str, label: u8, value: f64, resolution: f64, unit: &str) -> Arinc429Word {
    let raw_word = encode_bnr_word(label, 0b01, value, resolution, 0b11);
    let (_, decoded_val, parity_ok) = decode_bnr_word(raw_word, resolution);
    Arinc429Word {
        name: name.to_string(),
        label_octal: format!("{label:03o}"),
        label,
        sdi: 0b01,
        ssm: 0b11,
        parity_ok,
        raw_word,
        hex: format!("0x{raw_word:08X}"),
        binary: format!("{raw_word:032b}"),
        value: decoded_val,
        unit: unit.to_string(),
    }
}

/// Encode all primary flight parameters into standard ARINC 429 words.
pub fn encode_flight_words(p: &FlightParameters) -> Vec<Arinc429Word> {
    vec![
        make_word("Pressure Altitude", labels::ALTITUDE, p.altitude, 1.0, "ft"),
        make_word(
            "Computed Airspeed",
            labels::AIRSPEED,
            p.airspeed,
            0.0625,
            "kt",
        ),
        make_word(
            "Vertical Speed",
            labels::VERTICAL_SPEED,
            p.vertical_speed,
            1.0,
            "fpm",
        ),
        make_word(
            "True Heading",
            labels::TRUE_HEADING,
            p.true_heading,
            0.0055,
            "deg",
        ),
        make_word(
            "Pitch Angle",
            labels::PITCH_ANGLE,
            p.pitch_angle,
            0.0055,
            "deg",
        ),
        make_word(
            "Roll Angle",
            labels::ROLL_ANGLE,
            p.roll_angle,
            0.0055,
            "deg",
        ),
        make_word(
            "Ground Speed",
            labels::GROUND_SPEED,
            p.ground_speed,
            0.0625,
            "kt",
        ),
        make_word("Latitude", labels::LATITUDE, p.latitude, 0.0006866, "deg"),
        make_word(
            "Longitude",
            labels::LONGITUDE,
            p.longitude,
            0.0006866,
            "deg",
        ),
    ]
}

/// Decode a list of ARINC 429 words back into FlightParameters (updating matching labels).
pub fn decode_flight_words(words: &[Arinc429Word]) -> FlightParameters {
    let mut p = FlightParameters::default();
    for w in words {
        match w.label {
            labels::ALTITUDE => p.altitude = w.value,
            labels::AIRSPEED => p.airspeed = w.value,
            labels::VERTICAL_SPEED => p.vertical_speed = w.value,
            labels::TRUE_HEADING => p.true_heading = w.value,
            labels::PITCH_ANGLE => p.pitch_angle = w.value,
            labels::ROLL_ANGLE => p.roll_angle = w.value,
            labels::GROUND_SPEED => p.ground_speed = w.value,
            labels::LATITUDE => p.latitude = w.value,
            labels::LONGITUDE => p.longitude = w.value,
            _ => {}
        }
    }
    p
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bnr_round_trip_positive_and_negative() {
        let word = encode_bnr_word(labels::ALTITUDE, 1, 35000.0, 1.0, 3);
        let (lbl, val, ok) = decode_bnr_word(word, 1.0);
        assert!(ok);
        assert_eq!(lbl, labels::ALTITUDE);
        assert!((val - 35000.0).abs() < 1.0);

        let neg_word = encode_bnr_word(labels::PITCH_ANGLE, 1, -12.5, 0.0055, 3);
        let (lbl2, val2, ok2) = decode_bnr_word(neg_word, 0.0055);
        assert!(ok2);
        assert_eq!(lbl2, labels::PITCH_ANGLE);
        assert!((val2 - (-12.5)).abs() < 0.01);
    }

    #[test]
    fn encode_decode_flight_words_preserves_values() {
        let params = FlightParameters::default();
        let words = encode_flight_words(&params);
        assert_eq!(words.len(), 9);
        assert!(words.iter().all(|w| w.parity_ok));
        let decoded = decode_flight_words(&words);
        assert!((decoded.altitude - params.altitude).abs() < 1.0);
        assert!((decoded.airspeed - params.airspeed).abs() < 0.1);
        assert!((decoded.longitude - params.longitude).abs() < 0.01);
    }
}
