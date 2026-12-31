#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace aircraft {

inline constexpr std::string_view kPrefix = "aircraft";
inline constexpr std::string_view kAllAircraftFilter = "aircraft/#";

inline constexpr std::string_view kSystemStats = "aircraft/system/stats";
inline constexpr std::string_view kSystemHealthPrefix = "aircraft/system/health/";

inline constexpr std::string_view kUciCmdFilter = "aircraft/uci/cmd/#";
inline constexpr std::string_view kUciCmdPrefix = "aircraft/uci/cmd/";
inline constexpr std::string_view kUciStatePrefix = "aircraft/uci/state/";
inline constexpr std::string_view kUciAckFilter = "aircraft/uci/ack/#";
inline constexpr std::string_view kUciAckPrefix = "aircraft/uci/ack/";

inline constexpr std::string_view kA429Frame = "aircraft/a429/frame";
inline constexpr std::string_view kA429Cmd = "aircraft/a429/cmd";

inline constexpr std::string_view kCmdExecPrefix = "aircraft/cmd/exec/";
inline constexpr std::string_view kCmdExecFilter = "aircraft/cmd/exec/#";
inline constexpr std::string_view kCmdOutputPrefix = "aircraft/cmd/output/";
inline constexpr std::string_view kCmdOutputFilter = "aircraft/cmd/output/#";
inline constexpr std::string_view kCmdResultPrefix = "aircraft/cmd/result/";
inline constexpr std::string_view kCmdResultFilter = "aircraft/cmd/result/#";
inline constexpr std::string_view kCmdStatusPrefix = "aircraft/cmd/status/";
inline constexpr std::string_view kCmdStatusFilter = "aircraft/cmd/status/#";

inline constexpr std::string_view kLogsRequestPrefix = "aircraft/logs/request/";
inline constexpr std::string_view kLogsRequestFilter = "aircraft/logs/request/#";
inline constexpr std::string_view kLogsReadyPrefix = "aircraft/logs/ready/";
inline constexpr std::string_view kLogsReadyFilter = "aircraft/logs/ready/#";

inline constexpr std::string_view kAppsCmdPrefix = "aircraft/apps/cmd/";
inline constexpr std::string_view kAppsCmdFilter = "aircraft/apps/cmd/#";
inline constexpr std::string_view kAppsState = "aircraft/apps/state";
inline constexpr std::string_view kAppsAckPrefix = "aircraft/apps/ack/";
inline constexpr std::string_view kAppsAckFilter = "aircraft/apps/ack/#";

inline constexpr std::size_t kMaxSegmentLen = 64;
inline constexpr std::size_t kMaxTopicLen = 256;

inline bool is_safe_segment(std::string_view seg) {
  if (seg.empty() || seg.size() > kMaxSegmentLen) return false;
  if (seg.find("..") != std::string_view::npos) return false;
  for (unsigned char ch : seg) {
    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                    (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
                    ch == ':' || ch == '@';
    if (!ok) return false;
  }
  return true;
}

inline bool is_valid_topic(std::string_view topic) {
  if (topic.empty() || topic.size() > kMaxTopicLen) return false;
  if (topic.find("..") != std::string_view::npos) return false;
  for (unsigned char ch : topic) {
    if (ch < 0x20 || ch == 0x7f) return false;
  }
  return true;
}

inline bool is_external_allowed_topic(std::string_view topic) {
  if (!is_valid_topic(topic)) return false;
  constexpr std::string_view kAllowedPrefixes[] = {
      "aircraft/a429/",
      "aircraft/host/",
      "aircraft/telemetry/",
  };
  for (const auto prefix : kAllowedPrefixes) {
    if (topic.size() > prefix.size() && topic.substr(0, prefix.size()) == prefix) {
      return true;
    }
  }
  return false;
}

inline std::optional<std::string> build_single_topic(std::string_view prefix,
                                                     std::string_view seg) {
  if (!is_safe_segment(seg)) return std::nullopt;
  std::string out;
  out.reserve(prefix.size() + seg.size());
  out.append(prefix);
  out.append(seg);
  return out;
}

inline std::optional<std::string> health_topic(std::string_view service) {
  return build_single_topic(kSystemHealthPrefix, service);
}

inline std::optional<std::string> uci_cmd_topic(std::string_view pkg,
                                                std::string_view section) {
  if (!is_safe_segment(pkg) || !is_safe_segment(section)) return std::nullopt;
  std::string out;
  out.reserve(kUciCmdPrefix.size() + pkg.size() + 1 + section.size());
  out.append(kUciCmdPrefix);
  out.append(pkg);
  out.push_back('/');
  out.append(section);
  return out;
}

inline std::optional<std::string> uci_state_topic(std::string_view pkg) {
  return build_single_topic(kUciStatePrefix, pkg);
}

inline std::optional<std::string> uci_ack_topic(std::string_view req_id) {
  return build_single_topic(kUciAckPrefix, req_id);
}

inline std::optional<std::string> cmd_exec_topic(std::string_view target) {
  return build_single_topic(kCmdExecPrefix, target);
}

inline std::optional<std::string> cmd_output_topic(std::string_view req_id) {
  return build_single_topic(kCmdOutputPrefix, req_id);
}

inline std::optional<std::string> cmd_result_topic(std::string_view req_id) {
  return build_single_topic(kCmdResultPrefix, req_id);
}

inline std::optional<std::string> cmd_status_topic(std::string_view req_id) {
  return build_single_topic(kCmdStatusPrefix, req_id);
}

inline std::optional<std::string> logs_request_topic(std::string_view target) {
  return build_single_topic(kLogsRequestPrefix, target);
}

inline std::optional<std::string> logs_ready_topic(std::string_view req_id) {
  return build_single_topic(kLogsReadyPrefix, req_id);
}

inline std::optional<std::string_view> parse_target_suffix(std::string_view prefix,
                                                           std::string_view topic) {
  if (topic.size() <= prefix.size() || topic.substr(0, prefix.size()) != prefix) {
    return std::nullopt;
  }
  const std::string_view target = topic.substr(prefix.size());
  if (target.find('/') != std::string_view::npos || !is_safe_segment(target)) {
    return std::nullopt;
  }
  return target;
}

inline std::optional<std::string_view> parse_cmd_exec_target(std::string_view topic) {
  return parse_target_suffix(kCmdExecPrefix, topic);
}

inline std::optional<std::string_view> parse_logs_request_target(std::string_view topic) {
  return parse_target_suffix(kLogsRequestPrefix, topic);
}

inline std::optional<std::string> apps_cmd_topic(std::string_view service) {
  return build_single_topic(kAppsCmdPrefix, service);
}

inline std::optional<std::string> apps_ack_topic(std::string_view req_id) {
  return build_single_topic(kAppsAckPrefix, req_id);
}

inline std::optional<std::string_view> parse_apps_cmd_service(std::string_view topic) {
  return parse_target_suffix(kAppsCmdPrefix, topic);
}

}  // namespace aircraft
