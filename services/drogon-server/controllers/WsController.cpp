#include "controllers/WsController.h"

#include "auth/SessionStore.h"
#include "filters/AuthUtils.h"
#include "state/TopicCache.h"

#include <json/json.h>

#include <cstdlib>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>

namespace api {

namespace {

std::mutex g_clients_mu;
std::unordered_set<drogon::WebSocketConnectionPtr> g_clients;

bool is_authorized_token(std::string_view token) {
  if (token.empty()) {
    return false;
  }
  if (SessionStore::instance().lookup(token).has_value()) {
    return true;
  }
  const char* expected_env = std::getenv("DROGON_API_TOKEN");
  return expected_env != nullptr && expected_env[0] != '\0' &&
         constant_time_equal(token, expected_env);
}

std::string extract_ws_token(const drogon::HttpRequestPtr& req) {
  constexpr std::string_view kPrefix = "Bearer ";
  const std::string auth_header = req->getHeader("Authorization");
  if (auth_header.size() > kPrefix.size() &&
      std::string_view(auth_header).substr(0, kPrefix.size()) == kPrefix) {
    return auth_header.substr(kPrefix.size());
  }
  return req->getParameter("token");
}

Json::Value parse_payload_or_string(const std::string& raw) {
  Json::CharReaderBuilder builder;
  Json::Value parsed;
  std::string errs;
  std::istringstream iss(raw);
  if (Json::parseFromStream(builder, iss, &parsed, &errs)) {
    return parsed;
  }
  return Json::Value(raw);
}

}  // namespace

void WsController::handleNewConnection(const drogon::HttpRequestPtr& req,
                                       const drogon::WebSocketConnectionPtr& conn) {
  const std::string token = extract_ws_token(req);
  if (!is_authorized_token(token)) {
    LOG_WARN << "Rejected unauthenticated WebSocket connection";
    conn->shutdown(drogon::CloseCode::kViolation, "unauthorized");
    return;
  }

  {
    std::scoped_lock lock(g_clients_mu);
    g_clients.insert(conn);
  }
  LOG_INFO << "WebSocket client connected (total=" << client_count() << ")";
}

void WsController::handleNewMessage(const drogon::WebSocketConnectionPtr& conn,
                                    std::string&& message,
                                    const drogon::WebSocketMessageType& type) {
  if (type != drogon::WebSocketMessageType::Text) {
    return;
  }
  if (message == "ping") {
    conn->send(R"({"type":"pong"})");
  }
}

void WsController::handleConnectionClosed(const drogon::WebSocketConnectionPtr& conn) {
  std::scoped_lock lock(g_clients_mu);
  g_clients.erase(conn);
}

void WsController::broadcast(const std::string& topic,
                             const std::string& payload,
                             int64_t updated_at_ms) {
  if (!TopicCache::is_external_allowed_topic(topic)) {
    return;
  }

  Json::Value event;
  event["topic"] = topic;
  event["updated_at_ms"] = static_cast<Json::Int64>(updated_at_ms);
  event["payload"] = parse_payload_or_string(payload);

  Json::StreamWriterBuilder writer;
  writer["indentation"] = "";
  const std::string serialized = Json::writeString(writer, event);

  std::scoped_lock lock(g_clients_mu);
  for (auto it = g_clients.begin(); it != g_clients.end();) {
    if (*it && (*it)->connected()) {
      (*it)->send(serialized);
      ++it;
    } else {
      it = g_clients.erase(it);
    }
  }
}

size_t WsController::client_count() {
  std::scoped_lock lock(g_clients_mu);
  return g_clients.size();
}

}  // namespace api
