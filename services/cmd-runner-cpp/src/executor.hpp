#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace cmd_runner {

struct ExecResult {
  bool ok = false;
  int exit_code = -1;
  bool has_exit_code = false;
  std::string stdout_data;
  std::string stderr_data;
  std::string error;
  std::uint64_t duration_ms = 0;
};

std::unordered_set<std::string> default_allowlist();

bool is_safe_command_name(const std::string& cmd);

const char* exec_status_label(const ExecResult& res);

ExecResult run_command_execvp(const std::string& command,
                              const std::vector<std::string>& args,
                              int timeout_ms,
                              std::size_t max_output_bytes = 64 * 1024);

ExecResult run_allowlisted(const std::string& command,
                           const std::vector<std::string>& args,
                           const std::unordered_set<std::string>& allowlist,
                           int timeout_ms);

}  // namespace cmd_runner
