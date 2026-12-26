#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace api {

struct UciPublishValidation {
  bool ok = false;
  std::string error;
};

class UciPublishValidator final {
 public:
  static constexpr std::size_t kMaxIdentifierLen = 64;
  static constexpr std::size_t kMaxPayloadBytes = 64 * 1024;
  static constexpr std::string_view kCmdPrefix = "aircraft/uci/cmd/";

  static bool is_allowed_package(std::string_view pkg) {
    constexpr std::string_view kAllowed[] = {
        "aircraft",
        "dhcp",
        "firewall",
        "network",
        "system",
        "wireless",
    };
    for (const auto allowed : kAllowed) {
      if (pkg == allowed) return true;
    }
    return false;
  }

  static bool is_safe_identifier(std::string_view id) {
    if (id.empty() || id.size() > kMaxIdentifierLen) return false;
    if (id.find("..") != std::string_view::npos) return false;
    for (unsigned char ch : id) {
      const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
                      ch == ':' || ch == '@';
      if (!ok) return false;
    }
    return true;
  }

  static bool is_allowed_op(std::string_view op) {
    return op == "set" || op == "create" || op == "delete";
  }

  static UciPublishValidation validate(std::string_view topic,
                                       std::string_view op,
                                       bool retained,
                                       std::size_t payload_bytes) {
    if (retained) {
      return {false, "UCI command publishes must use retained=false"};
    }
    if (topic.size() <= kCmdPrefix.size() ||
        topic.substr(0, kCmdPrefix.size()) != kCmdPrefix) {
      return {false, "topic must start with aircraft/uci/cmd/"};
    }

    const std::string_view rest = topic.substr(kCmdPrefix.size());
    const std::size_t slash = rest.find('/');
    if (slash == std::string_view::npos) {
      return {false, "topic must be aircraft/uci/cmd/{pkg}/{section}"};
    }
    const std::string_view pkg = rest.substr(0, slash);
    const std::string_view section = rest.substr(slash + 1);
    if (section.find('/') != std::string_view::npos) {
      return {false, "topic must have exactly 5 segments"};
    }
    if (!is_allowed_package(pkg)) {
      return {false, "UCI package is not allowlisted"};
    }
    if (!is_safe_identifier(section)) {
      return {false, "invalid UCI section identifier"};
    }
    if (!is_allowed_op(op)) {
      return {false, "op must be set, create, or delete"};
    }
    if (payload_bytes == 0 || payload_bytes > kMaxPayloadBytes) {
      return {false, "payload size out of bounds"};
    }

    return {true, ""};
  }
};

}  // namespace api
