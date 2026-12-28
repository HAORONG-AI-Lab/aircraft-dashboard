#include "aircraft/log_crypto.hpp"

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <array>
#include <cstring>
#include <memory>

namespace aircraft {

namespace {

struct CipherCtxDeleter {
  void operator()(EVP_CIPHER_CTX* ctx) const { EVP_CIPHER_CTX_free(ctx); }
};

using CipherCtxPtr = std::unique_ptr<EVP_CIPHER_CTX, CipherCtxDeleter>;

bool derive_key(std::string_view passphrase,
                const std::uint8_t* salt,
                std::array<std::uint8_t, kAlgeKeyLen>& out_key) {
  const int rc = PKCS5_PBKDF2_HMAC(passphrase.data(),
                                   static_cast<int>(passphrase.size()),
                                   salt,
                                   static_cast<int>(kAlgeSaltLen),
                                   kAlgePbkdf2Iters,
                                   EVP_sha256(),
                                   static_cast<int>(out_key.size()),
                                   out_key.data());
  return rc == 1;
}

}  // namespace

bool validate_passphrase(std::string_view passphrase) {
  return passphrase.size() >= kMinPassphraseLen;
}

CryptoResult encrypt_envelope(const std::vector<std::uint8_t>& payload,
                              std::string_view passphrase) {
  if (!validate_passphrase(passphrase)) {
    return {false, {}, "encryption key must be at least 16 characters"};
  }

  std::array<std::uint8_t, kAlgeSaltLen> salt{};
  std::array<std::uint8_t, kAlgeNonceLen> nonce{};
  if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1 ||
      RAND_bytes(nonce.data(), static_cast<int>(nonce.size())) != 1) {
    return {false, {}, "failed to generate random salt/nonce"};
  }

  std::array<std::uint8_t, kAlgeKeyLen> key{};
  if (!derive_key(passphrase, salt.data(), key)) {
    return {false, {}, "PBKDF2 key derivation failed"};
  }

  std::array<std::uint8_t, kAlgeHeaderLen> header{};
  std::memcpy(header.data(), kAlgeMagic, 4);
  header[4] = kAlgeVersion;
  std::memcpy(header.data() + 5, salt.data(), kAlgeSaltLen);
  std::memcpy(header.data() + 5 + kAlgeSaltLen, nonce.data(), kAlgeNonceLen);

  CipherCtxPtr ctx(EVP_CIPHER_CTX_new());
  if (!ctx) {
    return {false, {}, "failed to allocate EVP_CIPHER_CTX"};
  }

  if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
      EVP_CIPHER_CTX_ctrl(ctx.get(),
                          EVP_CTRL_GCM_SET_IVLEN,
                          static_cast<int>(nonce.size()),
                          nullptr) != 1 ||
      EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), nonce.data()) != 1) {
    return {false, {}, "failed to initialize AES-256-GCM encryption"};
  }

  int len = 0;
  if (EVP_EncryptUpdate(ctx.get(),
                        nullptr,
                        &len,
                        header.data(),
                        static_cast<int>(header.size())) != 1) {
    return {false, {}, "failed to authenticate ALGE header"};
  }

  std::vector<std::uint8_t> out;
  out.resize(kAlgeHeaderLen + payload.size() + kAlgeTagLen);
  std::memcpy(out.data(), header.data(), kAlgeHeaderLen);

  int out_len = 0;
  if (!payload.empty()) {
    if (EVP_EncryptUpdate(ctx.get(),
                          out.data() + kAlgeHeaderLen,
                          &out_len,
                          payload.data(),
                          static_cast<int>(payload.size())) != 1) {
      return {false, {}, "AES-256-GCM encrypt update failed"};
    }
  }

  int final_len = 0;
  if (EVP_EncryptFinal_ex(ctx.get(), out.data() + kAlgeHeaderLen + out_len, &final_len) != 1) {
    return {false, {}, "AES-256-GCM encrypt final failed"};
  }

  const std::size_t ct_len = static_cast<std::size_t>(out_len + final_len);
  if (EVP_CIPHER_CTX_ctrl(ctx.get(),
                          EVP_CTRL_GCM_GET_TAG,
                          static_cast<int>(kAlgeTagLen),
                          out.data() + kAlgeHeaderLen + ct_len) != 1) {
    return {false, {}, "failed to extract GCM tag"};
  }

  out.resize(kAlgeHeaderLen + ct_len + kAlgeTagLen);
  return {true, std::move(out), ""};
}

CryptoResult decrypt_envelope(const std::vector<std::uint8_t>& blob,
                              std::string_view passphrase) {
  if (!validate_passphrase(passphrase)) {
    return {false, {}, "encryption key must be at least 16 characters"};
  }
  if (blob.size() < kAlgeHeaderLen + kAlgeTagLen) {
    return {false, {}, "encrypted log blob is too short"};
  }
  if (std::memcmp(blob.data(), kAlgeMagic, 4) != 0) {
    return {false, {}, "invalid encrypted log magic header"};
  }
  if (blob[4] != kAlgeVersion) {
    return {false, {}, "unsupported encrypted log version"};
  }

  const std::uint8_t* header = blob.data();
  const std::uint8_t* salt = header + 5;
  const std::uint8_t* nonce = header + 5 + kAlgeSaltLen;
  const std::size_t ct_len = blob.size() - kAlgeHeaderLen - kAlgeTagLen;
  const std::uint8_t* ct = blob.data() + kAlgeHeaderLen;
  std::array<std::uint8_t, kAlgeTagLen> tag{};
  std::memcpy(tag.data(), blob.data() + kAlgeHeaderLen + ct_len, kAlgeTagLen);

  std::array<std::uint8_t, kAlgeKeyLen> key{};
  if (!derive_key(passphrase, salt, key)) {
    return {false, {}, "PBKDF2 key derivation failed"};
  }

  CipherCtxPtr ctx(EVP_CIPHER_CTX_new());
  if (!ctx) {
    return {false, {}, "failed to allocate EVP_CIPHER_CTX"};
  }

  if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
      EVP_CIPHER_CTX_ctrl(ctx.get(),
                          EVP_CTRL_GCM_SET_IVLEN,
                          static_cast<int>(kAlgeNonceLen),
                          nullptr) != 1 ||
      EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), nonce) != 1) {
    return {false, {}, "failed to initialize AES-256-GCM decryption"};
  }

  int len = 0;
  if (EVP_DecryptUpdate(ctx.get(),
                        nullptr,
                        &len,
                        header,
                        static_cast<int>(kAlgeHeaderLen)) != 1) {
    return {false, {}, "failed to authenticate ALGE header"};
  }

  std::vector<std::uint8_t> plain(ct_len);
  int out_len = 0;
  if (ct_len > 0) {
    if (EVP_DecryptUpdate(ctx.get(),
                          plain.data(),
                          &out_len,
                          ct,
                          static_cast<int>(ct_len)) != 1) {
      return {false, {}, "AES-256-GCM decrypt update failed"};
    }
  }

  if (EVP_CIPHER_CTX_ctrl(ctx.get(),
                          EVP_CTRL_GCM_SET_TAG,
                          static_cast<int>(kAlgeTagLen),
                          tag.data()) != 1) {
    return {false, {}, "failed to set GCM tag"};
  }

  int final_len = 0;
  if (EVP_DecryptFinal_ex(ctx.get(), plain.data() + out_len, &final_len) != 1) {
    return {false, {}, "decryption failed (wrong key or tampered data)"};
  }

  plain.resize(static_cast<std::size_t>(out_len + final_len));
  return {true, std::move(plain), ""};
}

}  // namespace aircraft
