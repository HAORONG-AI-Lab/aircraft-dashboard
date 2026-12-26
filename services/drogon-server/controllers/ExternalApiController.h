#pragma once

#include <drogon/HttpController.h>

#include <functional>

namespace api {

class ExternalApiController final : public drogon::HttpController<ExternalApiController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(ExternalApiController::telemetry,
                "/api/v1/telemetry",
                drogon::Get,
                "api::AuthFilter");
  ADD_METHOD_TO(ExternalApiController::topics,
                "/api/v1/topics",
                drogon::Get,
                "api::AuthFilter");
  METHOD_LIST_END

  void telemetry(const drogon::HttpRequestPtr& req,
                 std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

  void topics(const drogon::HttpRequestPtr& req,
              std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;
};

}  // namespace api
