#include "controllers/AuthController.h"

#include "auth/SessionStore.h"
#include "auth/UserStore.h"

#include <json/json.h>

#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>

namespace api {

namespace {

std::mutex g_store_mu;

UserStore& shared_user_store() {
  const char* env_path = std::getenv("DROGON_USER_DB");
  static UserStore store(env_path && env_path[0] != '\0' ? env_path : "data/users.db");
  return store;
}

drogon::HttpResponsePtr json_error(drogon::HttpStatusCode code, const std::string& message) {
  Json::Value body;
  body["error"] = message;
  auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
  resp->setStatusCode(code);
  return resp;
}

std::string_view bearer_token(const std::string& header) {
  constexpr std::string_view kPrefix = "Bearer ";
  if (header.size() <= kPrefix.size() ||
      std::string_view(header).substr(0, kPrefix.size()) != kPrefix) {
    return {};
  }
  return std::string_view(header).substr(kPrefix.size());
}

}  // namespace

void AuthController::registerUser(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  const auto json = req->getJsonObject();
  if (!json || !(*json)["username"].isString() || !(*json)["password"].isString()) {
    callback(json_error(drogon::k400BadRequest, "username and password are required"));
    return;
  }

  const std::string username = (*json)["username"].asString();
  const std::string password = (*json)["password"].asString();

  CreateUserStatus status;
  {
    std::scoped_lock lock(g_store_mu);
    status = shared_user_store().create_user(username, password, "user");
  }

  if (status == CreateUserStatus::InvalidInput) {
    callback(json_error(drogon::k400BadRequest, "username must be 3-64 chars and password >= 8 chars"));
    return;
  }
  if (status == CreateUserStatus::AlreadyExists) {
    callback(json_error(drogon::k409Conflict, "username already exists"));
    return;
  }
  if (status != CreateUserStatus::Created) {
    callback(json_error(drogon::k500InternalServerError, "failed to create user"));
    return;
  }

  Json::Value body;
  body["username"] = username;
  body["status"] = "created";
  auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
  resp->setStatusCode(drogon::k201Created);
  callback(resp);
}

void AuthController::login(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  const auto json = req->getJsonObject();
  if (!json || !(*json)["username"].isString() || !(*json)["password"].isString()) {
    callback(json_error(drogon::k400BadRequest, "username and password are required"));
    return;
  }

  const std::string username = (*json)["username"].asString();
  const std::string password = (*json)["password"].asString();

  std::optional<UserRecord> user;
  {
    std::scoped_lock lock(g_store_mu);
    user = shared_user_store().verify_login(username, password);
  }
  if (!user.has_value()) {
    callback(json_error(drogon::k401Unauthorized, "invalid username or password"));
    return;
  }

  const auto token = SessionStore::instance().issue_token(*user);
  if (!token.has_value()) {
    callback(json_error(drogon::k500InternalServerError, "failed to issue session token"));
    return;
  }

  Json::Value body;
  body["token"] = *token;
  body["username"] = user->username;
  body["role"] = user->role;
  callback(drogon::HttpResponse::newHttpJsonResponse(body));
}

void AuthController::me(const drogon::HttpRequestPtr& req,
                        std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  const std::string auth_header = req->getHeader("Authorization");
  const std::string_view token = bearer_token(auth_header);
  if (const auto user = SessionStore::instance().lookup(token); user.has_value()) {
    Json::Value body;
    body["username"] = user->username;
    body["role"] = user->role;
    body["auth_type"] = "session";
    callback(drogon::HttpResponse::newHttpJsonResponse(body));
    return;
  }

  Json::Value body;
  body["username"] = "api-token";
  body["role"] = "admin";
  body["auth_type"] = "env";
  callback(drogon::HttpResponse::newHttpJsonResponse(body));
}

void AuthController::logout(const drogon::HttpRequestPtr& req,
                            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  const std::string auth_header = req->getHeader("Authorization");
  const std::string_view token = bearer_token(auth_header);
  const bool revoked = SessionStore::instance().revoke(token);

  Json::Value body;
  body["status"] = revoked ? "logged_out" : "noop";
  callback(drogon::HttpResponse::newHttpJsonResponse(body));
}

}  // namespace api
