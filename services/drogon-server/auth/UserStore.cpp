#include "auth/UserStore.h"

#include "filters/AuthUtils.h"

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sqlite3.h>

#include <array>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace api {

namespace {

constexpr int kPbkdf2Iterations = 100000;
constexpr size_t kSaltLen = 16;
constexpr size_t kHashLen = 32;

std::string to_hex(const unsigned char* data, size_t len) {
  std::ostringstream oss;
  oss << std::hex << std::setfill('0');
  for (size_t i = 0; i < len; ++i) {
    oss << std::setw(2) << static_cast<int>(data[i]);
  }
  return oss.str();
}

bool from_hex(std::string_view hex, std::vector<unsigned char>& out) {
  if (hex.size() % 2 != 0) return false;
  out.clear();
  out.reserve(hex.size() / 2);
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (size_t i = 0; i < hex.size(); i += 2) {
    const int hi = nibble(hex[i]);
    const int lo = nibble(hex[i + 1]);
    if (hi < 0 || lo < 0) return false;
    out.push_back(static_cast<unsigned char>((hi << 4) | lo));
  }
  return true;
}

std::optional<std::string> derive_hash_hex(std::string_view password,
                                           const unsigned char* salt,
                                           size_t salt_len) {
  std::array<unsigned char, kHashLen> digest{};
  const int rc = PKCS5_PBKDF2_HMAC(password.data(),
                                   static_cast<int>(password.size()),
                                   salt,
                                   static_cast<int>(salt_len),
                                   kPbkdf2Iterations,
                                   EVP_sha256(),
                                   static_cast<int>(digest.size()),
                                   digest.data());
  if (rc != 1) return std::nullopt;
  return to_hex(digest.data(), digest.size());
}

struct StmtGuard {
  sqlite3_stmt* stmt = nullptr;
  ~StmtGuard() {
    if (stmt) sqlite3_finalize(stmt);
  }
};

}  // namespace

UserStore::UserStore(const std::string& db_path) {
  if (db_path != ":memory:") {
    std::error_code ec;
    const auto parent = std::filesystem::path(db_path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
  }
  if (sqlite3_open(db_path.c_str(), &db_) != SQLITE_OK) {
    if (db_) {
      sqlite3_close(db_);
      db_ = nullptr;
    }
    return;
  }
  if (!init_schema()) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

UserStore::~UserStore() {
  if (db_) sqlite3_close(db_);
}

bool UserStore::init_schema() {
  const char* sql =
      "CREATE TABLE IF NOT EXISTS users ("
      "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
      "  username TEXT UNIQUE NOT NULL,"
      "  password_hash TEXT NOT NULL,"
      "  salt TEXT NOT NULL,"
      "  role TEXT NOT NULL DEFAULT 'user',"
      "  created_at INTEGER NOT NULL DEFAULT (strftime('%s','now'))"
      ");";
  return sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

CreateUserStatus UserStore::create_user(std::string_view username,
                                        std::string_view password,
                                        std::string_view role) {
  if (!db_) return CreateUserStatus::DbError;
  if (username.size() < 3 || username.size() > 64 || password.size() < 8) {
    return CreateUserStatus::InvalidInput;
  }

  std::array<unsigned char, kSaltLen> salt{};
  if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1) {
    return CreateUserStatus::DbError;
  }
  const auto hash_hex = derive_hash_hex(password, salt.data(), salt.size());
  if (!hash_hex.has_value()) return CreateUserStatus::DbError;
  const std::string salt_hex = to_hex(salt.data(), salt.size());

  const char* sql = "INSERT INTO users (username, password_hash, salt, role) VALUES (?, ?, ?, ?);";
  StmtGuard guard;
  if (sqlite3_prepare_v2(db_, sql, -1, &guard.stmt, nullptr) != SQLITE_OK) {
    return CreateUserStatus::DbError;
  }
  sqlite3_bind_text(guard.stmt, 1, username.data(), static_cast<int>(username.size()), SQLITE_TRANSIENT);
  sqlite3_bind_text(guard.stmt, 2, hash_hex->c_str(), static_cast<int>(hash_hex->size()), SQLITE_TRANSIENT);
  sqlite3_bind_text(guard.stmt, 3, salt_hex.c_str(), static_cast<int>(salt_hex.size()), SQLITE_TRANSIENT);
  sqlite3_bind_text(guard.stmt, 4, role.data(), static_cast<int>(role.size()), SQLITE_TRANSIENT);

  const int rc = sqlite3_step(guard.stmt);
  if (rc == SQLITE_DONE) return CreateUserStatus::Created;
  if (rc == SQLITE_CONSTRAINT) return CreateUserStatus::AlreadyExists;
  return CreateUserStatus::DbError;
}

std::optional<UserRecord> UserStore::verify_login(std::string_view username,
                                                  std::string_view password) const {
  if (!db_ || username.empty() || password.empty()) return std::nullopt;

  const char* sql = "SELECT id, username, password_hash, salt, role FROM users WHERE username = ? LIMIT 1;";
  StmtGuard guard;
  if (sqlite3_prepare_v2(db_, sql, -1, &guard.stmt, nullptr) != SQLITE_OK) {
    return std::nullopt;
  }
  sqlite3_bind_text(guard.stmt, 1, username.data(), static_cast<int>(username.size()), SQLITE_TRANSIENT);

  if (sqlite3_step(guard.stmt) != SQLITE_ROW) return std::nullopt;

  const int id = sqlite3_column_int(guard.stmt, 0);
  const auto* u_ptr = sqlite3_column_text(guard.stmt, 1);
  const auto* h_ptr = sqlite3_column_text(guard.stmt, 2);
  const auto* s_ptr = sqlite3_column_text(guard.stmt, 3);
  const auto* r_ptr = sqlite3_column_text(guard.stmt, 4);
  if (!u_ptr || !h_ptr || !s_ptr || !r_ptr) return std::nullopt;

  const std::string stored_user(reinterpret_cast<const char*>(u_ptr));
  const std::string stored_hash(reinterpret_cast<const char*>(h_ptr));
  const std::string stored_salt_hex(reinterpret_cast<const char*>(s_ptr));
  const std::string stored_role(reinterpret_cast<const char*>(r_ptr));

  std::vector<unsigned char> salt_bytes;
  if (!from_hex(stored_salt_hex, salt_bytes)) return std::nullopt;
  const auto computed_hash = derive_hash_hex(password, salt_bytes.data(), salt_bytes.size());
  if (!computed_hash.has_value()) return std::nullopt;
  if (!constant_time_equal(*computed_hash, stored_hash)) return std::nullopt;

  return UserRecord{id, stored_user, stored_role};
}

}  // namespace api
