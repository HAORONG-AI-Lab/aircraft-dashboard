#pragma once

#include <optional>
#include <string>
#include <string_view>

struct sqlite3;

namespace api {

struct UserRecord {
  int id = 0;
  std::string username;
  std::string role;
};

enum class CreateUserStatus {
  Created,
  InvalidInput,
  AlreadyExists,
  DbError,
};

class UserStore final {
 public:
  explicit UserStore(const std::string& db_path);
  ~UserStore();

  UserStore(const UserStore&) = delete;
  UserStore& operator=(const UserStore&) = delete;

  bool is_open() const { return db_ != nullptr; }

  CreateUserStatus create_user(std::string_view username,
                               std::string_view password,
                               std::string_view role = "user");

  std::optional<UserRecord> verify_login(std::string_view username,
                                         std::string_view password) const;

 private:
  bool init_schema();
  sqlite3* db_ = nullptr;
};

}  // namespace api
