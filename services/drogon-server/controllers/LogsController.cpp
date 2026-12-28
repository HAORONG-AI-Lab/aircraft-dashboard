#include "controllers/LogsController.h"

#include <json/json.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace api {

namespace {

namespace fs = std::filesystem;

fs::path logs_dir() {
  const char* env_dir = std::getenv("DROGON_LOGS_DIR");
  return fs::path(env_dir != nullptr && env_dir[0] != '\0' ? env_dir : "data/logs");
}

bool is_encrypted_log_filename(std::string_view name) {
  constexpr std::string_view kSuffix = ".log.gz.enc";
  return name.size() > kSuffix.size() &&
         name.substr(name.size() - kSuffix.size()) == kSuffix;
}

bool is_safe_log_filename(std::string_view name) {
  if (name.size() < 5 || name.size() > 128) return false;
  const bool valid_ext =
      is_encrypted_log_filename(name) || name.substr(name.size() - 4) == ".log";
  if (!valid_ext) return false;
  if (name.find("..") != std::string_view::npos) return false;
  for (unsigned char ch : name) {
    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                    (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
    if (!ok) return false;
  }
  return true;
}

drogon::HttpResponsePtr json_error(drogon::HttpStatusCode code, const std::string& message) {
  Json::Value body;
  body["error"] = message;
  auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
  resp->setStatusCode(code);
  return resp;
}

}  // namespace

void LogsController::listLogs(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback) const {
  const fs::path dir = logs_dir();
  Json::Value files(Json::arrayValue);

  if (fs::exists(dir) && fs::is_directory(dir)) {
    std::vector<std::pair<std::string, std::uintmax_t>> items;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
      if (ec || !entry.is_regular_file()) continue;
      const std::string name = entry.path().filename().string();
      if (!is_safe_log_filename(name)) continue;
      items.emplace_back(name, entry.file_size(ec));
    }
    std::sort(items.begin(), items.end());
    for (const auto& [name, size] : items) {
      Json::Value obj;
      obj["filename"] = name;
      obj["size_bytes"] = static_cast<Json::UInt64>(size);
      obj["encrypted"] = is_encrypted_log_filename(name);
      files.append(obj);
    }
  }

  Json::Value body;
  body["count"] = static_cast<Json::UInt64>(files.size());
  body["files"] = files;
  auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
  resp->addHeader("Cache-Control", "no-store");
  callback(resp);
}

void LogsController::downloadLog(
    const drogon::HttpRequestPtr& /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)>&& callback,
    const std::string& filename) const {
  if (!is_safe_log_filename(filename)) {
    callback(json_error(drogon::k400BadRequest, "invalid log filename"));
    return;
  }

  const fs::path target = logs_dir() / filename;
  std::error_code ec;
  if (!fs::exists(target, ec) || !fs::is_regular_file(target, ec)) {
    callback(json_error(drogon::k404NotFound, "log file not found"));
    return;
  }

  std::ifstream in(target, std::ios::binary);
  if (!in.is_open()) {
    callback(json_error(drogon::k500InternalServerError, "failed to read log file"));
    return;
  }
  std::ostringstream oss;
  oss << in.rdbuf();

  auto resp = drogon::HttpResponse::newHttpResponse();
  resp->setStatusCode(drogon::k200OK);
  resp->setContentTypeCode(is_encrypted_log_filename(filename)
                               ? drogon::CT_APPLICATION_OCTET_STREAM
                               : drogon::CT_TEXT_PLAIN);
  resp->setBody(oss.str());
  resp->addHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  resp->addHeader("Cache-Control", "no-store");
  callback(resp);
}

}  // namespace api
