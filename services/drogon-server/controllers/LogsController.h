#pragma once

#include <drogon/HttpController.h>

#include <functional>
#include <string>

namespace api {

class LogsController final : public drogon::HttpController<LogsController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(LogsController::listLogs, "/api/logs", drogon::Get, "api::AuthFilter");
  ADD_METHOD_TO(LogsController::downloadLog,
                "/api/logs/{filename}",
                drogon::Get,
                "api::AuthFilter");
  METHOD_LIST_END

  void listLogs(const drogon::HttpRequestPtr& req,
                std::function<void(const drogon::HttpResponsePtr&)>&& callback) const;

  void downloadLog(const drogon::HttpRequestPtr& req,
                   std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                   const std::string& filename) const;
};

}  // namespace api
