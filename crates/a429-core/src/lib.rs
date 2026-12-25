pub mod codec;
pub mod simulator;
pub mod types;

pub use codec::{decode_bnr_word, decode_flight_words, encode_bnr_word, encode_flight_words};
pub use simulator::FlightSimulator;
pub use types::{A429Command, A429Frame, Arinc429Word, FlightParameters, FlightPhase};

#[cfg(feature = "wasm")]
mod wasm_api {
    use super::*;
    use wasm_bindgen::prelude::*;

    #[wasm_bindgen]
    pub fn decode_arinc429_word(raw_word: u32) -> Result<JsValue, JsValue> {
        let decoded = Arinc429Word::from_raw(raw_word);
        serde_wasm_bindgen::to_value(&decoded).map_err(|e| JsValue::from_str(&e.to_string()))
    }

    #[wasm_bindgen]
    pub fn encode_flight_to_words(flight_js: JsValue) -> Result<JsValue, JsValue> {
        let params: FlightParameters = serde_wasm_bindgen::from_value(flight_js)
            .map_err(|e| JsValue::from_str(&e.to_string()))?;
        let words = encode_flight_words(&params);
        serde_wasm_bindgen::to_value(&words).map_err(|e| JsValue::from_str(&e.to_string()))
    }
}
