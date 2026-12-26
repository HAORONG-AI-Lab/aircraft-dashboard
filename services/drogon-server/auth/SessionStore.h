#pragma once

#include "auth/UserStore.h"

#include <openssl/rand.h>

#include <array>
#include <iomanip>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>

namespace api {

class SessionStore final {
 public:
  static SessionStore& instance() {
    static SessionStore s;
    return s;
  }

  std::optional<std::string> issue_token(const UserRecord& user) {
    std::array<unsigned char, 32> buf{};
    if (RAND_bytes(buf.data(), static_cast<int>(buf.size())) != 1) {
      return std::nullopt;
    }
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (unsigned char b : buf) {
      oss << std::setw(2) << static_cast<int>(b);
    }
    std::string token = oss.str();
    std::scoped_lock lock(mu_);
    sessions_.insert_or_assign(token, user);
    return token;
  }

  std::optional<UserRecord> lookup(std::string_view token) const {
    std::scoped_lock lock(mu_);
    const auto it = sessions_.find(std::string(token));
    if (it == sessions_.end()) return std::nullopt;
    return it->second;
  }

  bool revoke(std::string_view token) {
    std::scoped_lock lock(mu_);
    return sessions_.erase(std::string(token)) > 0;
  }

 private:
  mutable std::mutex mu_;
  std::unordered_map<std::string, UserRecord> sessions_;
};

}  // namespace api
