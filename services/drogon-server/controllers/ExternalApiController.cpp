#include "controllers/ExternalApiController.h"

#include "state/TopicCache.h"

#include <json/json.h>

#include <algorithm>
#include <chrono>
#include <sstream>
#include <string>

namespace api {

namespace {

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

void ExternalApiController::telemetry(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::system_clock::now().time_since_epoch())
                          .count();

  Json::Value telemetry;
  telemetry["altitude_ft"] = 35000.0;
  telemetry["airspeed_kt"] = 285.0;
  telemetry["ground_speed_kt"] = 455.0;
  telemetry["vertical_speed_fpm"] = 0.0;
  telemetry["heading_deg"] = 270.0;
  telemetry["pitch_deg"] = 2.2;
  telemetry["roll_deg"] = 0.0;
  telemetry["mach"] = 0.78;
  telemetry["phase"] = "cruise";

  Json::Value body;
  body["schema_version"] = "1.0";
  body["service"] = "drogon-dashboard-server";
  body["source"] = "stub";
  body["timestamp_ms"] = static_cast<Json::Int64>(now_ms);
  body["telemetry"] = telemetry;

  auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
  resp->addHeader("Cache-Control", "no-store");
  callback(resp);
}

void ExternalApiController::topics(
    const drogon::HttpRequestPtr& req,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  const std::string query_topic = req->getParameter("topic");
  if (!query_topic.empty()) {
    if (!TopicCache::is_valid_topic(query_topic)) {
      Json::Value err;
      err["error"] = "invalid topic";
      auto resp = drogon::HttpResponse::newHttpJsonResponse(err);
      resp->setStatusCode(drogon::k400BadRequest);
      callback(resp);
      return;
    }

    if (!TopicCache::is_external_allowed_topic(query_topic)) {
      Json::Value err;
      err["error"] = "topic not allowed for external access";
      err["topic"] = query_topic;
      auto resp = drogon::HttpResponse::newHttpJsonResponse(err);
      resp->setStatusCode(drogon::k403Forbidden);
      callback(resp);
      return;
    }

    const auto snap = TopicCache::instance().get(query_topic);
    if (!snap.has_value()) {
      Json::Value err;
      err["error"] = "topic not found";
      err["topic"] = query_topic;
      auto resp = drogon::HttpResponse::newHttpJsonResponse(err);
      resp->setStatusCode(drogon::k404NotFound);
      callback(resp);
      return;
    }

    Json::Value body;
    body["topic"] = snap->topic;
    body["updated_at_ms"] = static_cast<Json::Int64>(snap->updated_at_ms);
    body["payload"] = parse_payload_or_string(snap->payload);
    auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
    resp->addHeader("Cache-Control", "no-store");
    callback(resp);
    return;
  }

  auto names = TopicCache::instance().list_topics();
  names.erase(
      std::remove_if(names.begin(),
                     names.end(),
                     [](const std::string& t) { return !TopicCache::is_external_allowed_topic(t); }),
      names.end());
  std::sort(names.begin(), names.end());
  Json::Value arr(Json::arrayValue);
  for (const auto& t : names) {
    arr.append(t);
  }
  Json::Value body;
  body["count"] = static_cast<Json::UInt64>(names.size());
  body["topics"] = arr;
  auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
  resp->addHeader("Cache-Control", "no-store");
  callback(resp);
}

}  // namespace api
