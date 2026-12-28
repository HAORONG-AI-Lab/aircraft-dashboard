#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace app_manager {

struct PolicyDecision {
  bool ok = false;
  std::string error;
};

struct ActionResult {
  bool ok = false;
  int exit_code = -1;
  bool has_exit_code = false;
  std::string output;
  std::string error;
};

const std::vector<std::string>& managed_services();

bool is_protected_service(std::string_view service);

bool is_managed_service(std::string_view service);

bool is_allowed_action(std::string_view action);

PolicyDecision validate_app_command(std::string_view service, std::string_view action);

ActionResult execute_init_action(const std::string& service,
                                 const std::string& action,
                                 bool dry_run = false,
                                 int timeout_ms = 10000);

}  // namespace app_manager
