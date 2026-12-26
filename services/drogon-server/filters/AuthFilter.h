#pragma once

#include <drogon/HttpFilter.h>

namespace api {

class AuthFilter final : public drogon::HttpFilter<AuthFilter> {
 public:
  void doFilter(const drogon::HttpRequestPtr& req,
                drogon::FilterCallback&& fcb,
                drogon::FilterChainCallback&& fccb) override;
};

}  // namespace api
