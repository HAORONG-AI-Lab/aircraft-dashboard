#include "policy.hpp"

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

namespace app_manager {

namespace {

void close_if_valid(int& fd) {
  if (fd >= 0) {
    close(fd);
    fd = -1;
  }
}

}  // namespace

const std::vector<std::string>& managed_services() {
  static const std::vector<std::string> kServices = {
      "a429-sim",
      "cmd-runner",
      "log-collector",
      "mqtt-uci-server",
  };
  return kServices;
}

bool is_protected_service(std::string_view service) {
  return service == "mosquitto" || service == "dashboard-server" ||
         service == "app-manager" || service == "app-manager-cpp";
}

bool is_managed_service(std::string_view service) {
  const auto& list = managed_services();
  return std::find(list.begin(), list.end(), service) != list.end();
}

bool is_allowed_action(std::string_view action) {
  return action == "start" || action == "stop" || action == "restart" || action == "status";
}

PolicyDecision validate_app_command(std::string_view service, std::string_view action) {
  if (is_protected_service(service)) {
    return {false, "refusing to control protected control-plane service"};
  }
  if (!is_managed_service(service)) {
    return {false, "service is not in the managed allowlist"};
  }
  if (!is_allowed_action(action)) {
    return {false, "action must be start, stop, restart, or status"};
  }
  return {true, ""};
}

ActionResult execute_init_action(const std::string& service,
                                 const std::string& action,
                                 bool dry_run,
                                 int timeout_ms) {
  const auto decision = validate_app_command(service, action);
  if (!decision.ok) {
    return {false, -1, false, "", decision.error};
  }

  if (dry_run) {
    return {true, 0, true, "dry-run: /etc/init.d/" + service + " " + action, ""};
  }

  const std::string script = "/etc/init.d/" + service;
  int pfd[2] = {-1, -1};
  if (pipe(pfd) != 0) {
    return {false, -1, false, "", "pipe creation failed"};
  }

  const pid_t pid = fork();
  if (pid < 0) {
    close_if_valid(pfd[0]);
    close_if_valid(pfd[1]);
    return {false, -1, false, "", "fork failed"};
  }

  if (pid == 0) {
    dup2(pfd[1], STDOUT_FILENO);
    dup2(pfd[1], STDERR_FILENO);
    close_if_valid(pfd[0]);
    close_if_valid(pfd[1]);
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(script.c_str()));
    argv.push_back(const_cast<char*>(action.c_str()));
    argv.push_back(nullptr);
    execvp(script.c_str(), argv.data());
    _exit(127);
  }

  close_if_valid(pfd[1]);
  const auto start = std::chrono::steady_clock::now();
  bool timed_out = false;
  std::string output;
  char buf[1024];

  while (pfd[0] >= 0) {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    if (elapsed >= timeout_ms) {
      timed_out = true;
      kill(pid, SIGKILL);
      break;
    }
    struct pollfd pfd_ev{pfd[0], POLLIN, 0};
    const int wait_ms = static_cast<int>(std::min<long long>(200, timeout_ms - elapsed));
    const int prc = poll(&pfd_ev, 1, wait_ms > 0 ? wait_ms : 1);
    if (prc <= 0) continue;
    const ssize_t n = read(pfd[0], buf, sizeof(buf));
    if (n <= 0) {
      close_if_valid(pfd[0]);
    } else if (output.size() < 16 * 1024) {
      output.append(buf, static_cast<std::size_t>(n));
    }
  }
  close_if_valid(pfd[0]);

  int status = 0;
  waitpid(pid, &status, 0);
  if (timed_out) {
    return {false, -1, false, output, "timed out executing init script"};
  }
  if (WIFEXITED(status)) {
    const int code = WEXITSTATUS(status);
    const bool ok = (code == 0);
    return {ok, code, true, output, ok ? "" : "init script exited with code " + std::to_string(code)};
  }
  return {false, -1, false, output, "init script terminated by signal"};
}

}  // namespace app_manager
