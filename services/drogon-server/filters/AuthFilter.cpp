#include "filters/AuthFilter.h"
#include "auth/SessionStore.h"
#include "filters/AuthUtils.h"

#include <json/json.h>

#include <cstdlib>
#include <string>
#include <string_view>

namespace api {

namespace {

drogon::HttpResponsePtr unauthorized(std::string_view message) {
  Json::Value body;
  body["error"] = std::string(message);
  auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
  resp->setStatusCode(drogon::k401Unauthorized);
  return resp;
}

}  // namespace

void AuthFilter::doFilter(const drogon::HttpRequestPtr& req,
                          drogon::FilterCallback&& fcb,
                          drogon::FilterChainCallback&& fccb) {
  constexpr std::string_view kPrefix = "Bearer ";
  const std::string auth_header = req->getHeader("Authorization");
  if (auth_header.size() <= kPrefix.size() ||
      std::string_view(auth_header).substr(0, kPrefix.size()) != kPrefix) {
    fcb(unauthorized("missing bearer token"));
    return;
  }

  const std::string_view provided = std::string_view(auth_header).substr(kPrefix.size());

  if (SessionStore::instance().lookup(provided).has_value()) {
    fccb();
    return;
  }

  const char* expected_env = std::getenv("DROGON_API_TOKEN");
  if (expected_env && expected_env[0] != '\0' && constant_time_equal(provided, expected_env)) {
    fccb();
    return;
  }

  fcb(unauthorized("invalid bearer token"));
}

}  // namespace api
