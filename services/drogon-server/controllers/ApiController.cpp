#include "controllers/ApiController.h"

#include <json/json.h>

namespace api {

void ApiController::health(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  Json::Value body;
  body["status"] = "ok";
  body["service"] = "drogon-dashboard-server";
  body["runtime"] = "drogon-cpp20";
  callback(drogon::HttpResponse::newHttpJsonResponse(body));
}

void ApiController::info(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  Json::Value body;
  body["name"] = "aircraft-dashboard-drogon";
  body["role"] = "parallel-cpp-webserver";
  body["layout"] = "official-http-controller-h-cpp";
  callback(drogon::HttpResponse::newHttpJsonResponse(body));
}

void ApiController::protectedStatus(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  Json::Value body;
  body["authorized"] = true;
  body["filter"] = "api::AuthFilter";
  callback(drogon::HttpResponse::newHttpJsonResponse(body));
}

}  // namespace api
