#pragma once

#include <drogon/HttpController.h>

#include <functional>

namespace api {

class ApiController final : public drogon::HttpController<ApiController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(ApiController::health, "/api/health", drogon::Get);
  ADD_METHOD_TO(ApiController::info, "/api/info", drogon::Get);
  ADD_METHOD_TO(ApiController::protectedStatus, "/api/protected", drogon::Get, "api::AuthFilter");
  METHOD_LIST_END

  void health(const drogon::HttpRequestPtr& req,
              std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

  void info(const drogon::HttpRequestPtr& req,
            std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

  void protectedStatus(const drogon::HttpRequestPtr& req,
                       std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
};

}  // namespace api
