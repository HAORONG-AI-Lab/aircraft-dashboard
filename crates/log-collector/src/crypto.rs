use std::io::{Read, Write};
use std::num::NonZeroU32;

use anyhow::{Result, bail};
use flate2::Compression;
use flate2::read::GzDecoder;
use flate2::write::GzEncoder;
use ring::aead::{AES_256_GCM, Aad, LessSafeKey, NONCE_LEN, Nonce, UnboundKey};
use ring::pbkdf2;
use ring::rand::{SecureRandom, SystemRandom};

pub const MAGIC: &[u8; 4] = b"ALGE";
pub const VERSION: u8 = 1;
pub const SALT_LEN: usize = 16;
pub const HEADER_LEN: usize = MAGIC.len() + 1 + SALT_LEN + NONCE_LEN;
const KEY_LEN: usize = 32;
const TAG_LEN: usize = 16;
const PBKDF2_ITERS: u32 = 100_000;
pub const MIN_KEY_LEN: usize = 16;

pub fn validate_passphrase(passphrase: &str) -> Result<()> {
    if passphrase.len() < MIN_KEY_LEN {
        bail!("encryption key must be at least {MIN_KEY_LEN} characters");
    }
    Ok(())
}

fn derive_key(passphrase: &str, salt: &[u8]) -> Result<LessSafeKey> {
    let mut key_bytes = [0u8; KEY_LEN];
    let iters = NonZeroU32::new(PBKDF2_ITERS).expect("PBKDF2_ITERS is non-zero");
    pbkdf2::derive(
        pbkdf2::PBKDF2_HMAC_SHA256,
        iters,
        salt,
        passphrase.as_bytes(),
        &mut key_bytes,
    );
    let unbound = UnboundKey::new(&AES_256_GCM, &key_bytes)
        .map_err(|_| anyhow::anyhow!("failed to construct AES-256-GCM key"))?;
    Ok(LessSafeKey::new(unbound))
}

pub fn compress_and_encrypt(plaintext: &[u8], passphrase: &str) -> Result<Vec<u8>> {
    validate_passphrase(passphrase)?;

    let mut encoder = GzEncoder::new(Vec::new(), Compression::default());
    encoder.write_all(plaintext)?;
    let mut buf = encoder.finish()?;

    let rng = SystemRandom::new();
    let mut salt = [0u8; SALT_LEN];
    let mut nonce_bytes = [0u8; NONCE_LEN];
    rng.fill(&mut salt)
        .map_err(|_| anyhow::anyhow!("failed to generate random salt"))?;
    rng.fill(&mut nonce_bytes)
        .map_err(|_| anyhow::anyhow!("failed to generate random nonce"))?;

    let mut header = [0u8; HEADER_LEN];
    header[..4].copy_from_slice(MAGIC);
    header[4] = VERSION;
    header[5..5 + SALT_LEN].copy_from_slice(&salt);
    header[5 + SALT_LEN..HEADER_LEN].copy_from_slice(&nonce_bytes);

    let key = derive_key(passphrase, &salt)?;
    let nonce = Nonce::assume_unique_for_key(nonce_bytes);
    key.seal_in_place_append_tag(nonce, Aad::from(&header), &mut buf)
        .map_err(|_| anyhow::anyhow!("AES-256-GCM encryption failed"))?;

    let mut out = Vec::with_capacity(HEADER_LEN + buf.len());
    out.extend_from_slice(&header);
    out.extend_from_slice(&buf);
    Ok(out)
}

pub fn decrypt_and_decompress(blob: &[u8], passphrase: &str) -> Result<Vec<u8>> {
    validate_passphrase(passphrase)?;

    if blob.len() < HEADER_LEN + TAG_LEN {
        bail!("encrypted log blob is too short");
    }
    let header = &blob[..HEADER_LEN];
    if &header[..4] != MAGIC {
        bail!("invalid encrypted log magic header");
    }
    if header[4] != VERSION {
        bail!("unsupported encrypted log version: {}", header[4]);
    }

    let salt = &header[5..5 + SALT_LEN];
    let mut nonce_bytes = [0u8; NONCE_LEN];
    nonce_bytes.copy_from_slice(&header[5 + SALT_LEN..HEADER_LEN]);

    let key = derive_key(passphrase, salt)?;
    let nonce = Nonce::assume_unique_for_key(nonce_bytes);
    let mut ciphertext = blob[HEADER_LEN..].to_vec();
    let compressed = key
        .open_in_place(nonce, Aad::from(header), &mut ciphertext)
        .map_err(|_| anyhow::anyhow!("decryption failed (wrong key or tampered data)"))?;

    let mut decoder = GzDecoder::new(&*compressed);
    let mut plaintext = Vec::new();
    decoder.read_to_end(&mut plaintext)?;
    Ok(plaintext)
}

#[cfg(test)]
mod tests {
    use super::*;

    const TEST_KEY: &str = "test-encryption-key-0123456789";

    #[test]
    fn round_trip_compresses_and_hides_plaintext() {
        let plaintext = "Aircraft System Log Bundle line with repeated telemetry\n".repeat(120);
        let blob = compress_and_encrypt(plaintext.as_bytes(), TEST_KEY).unwrap();
        assert_eq!(&blob[..4], MAGIC);
        assert!(blob.len() < plaintext.len());
        assert!(!blob.windows(b"Aircraft".len()).any(|w| w == b"Aircraft"));

        let recovered = decrypt_and_decompress(&blob, TEST_KEY).unwrap();
        assert_eq!(recovered, plaintext.as_bytes());
    }

    #[test]
    fn rejects_wrong_passphrase() {
        let blob = compress_and_encrypt(b"sensitive avionics log", TEST_KEY).unwrap();
        assert!(decrypt_and_decompress(&blob, "wrong-encryption-key-0123456").is_err());
    }

    #[test]
    fn rejects_tampered_ciphertext() {
        let mut blob = compress_and_encrypt(b"sensitive avionics log", TEST_KEY).unwrap();
        let last = blob.len() - 1;
        blob[last] ^= 0xFF;
        assert!(decrypt_and_decompress(&blob, TEST_KEY).is_err());
    }

    #[test]
    fn rejects_short_passphrase() {
        assert!(compress_and_encrypt(b"hello", "too-short").is_err());
        assert!(validate_passphrase("short").is_err());
    }
}
