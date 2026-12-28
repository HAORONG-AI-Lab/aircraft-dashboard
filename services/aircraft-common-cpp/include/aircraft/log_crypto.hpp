#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aircraft {

inline constexpr std::uint8_t kAlgeMagic[4] = {'A', 'L', 'G', 'E'};
inline constexpr std::uint8_t kAlgeVersion = 1;
inline constexpr std::size_t kAlgeSaltLen = 16;
inline constexpr std::size_t kAlgeNonceLen = 12;
inline constexpr std::size_t kAlgeTagLen = 16;
inline constexpr std::size_t kAlgeHeaderLen = 4 + 1 + kAlgeSaltLen + kAlgeNonceLen;
inline constexpr std::size_t kAlgeKeyLen = 32;
inline constexpr int kAlgePbkdf2Iters = 100000;
inline constexpr std::size_t kMinPassphraseLen = 16;

struct CryptoResult {
  bool ok = false;
  std::vector<std::uint8_t> data;
  std::string error;
};

bool validate_passphrase(std::string_view passphrase);

CryptoResult encrypt_envelope(const std::vector<std::uint8_t>& payload,
                              std::string_view passphrase);

CryptoResult decrypt_envelope(const std::vector<std::uint8_t>& blob,
                              std::string_view passphrase);

}  // namespace aircraft
