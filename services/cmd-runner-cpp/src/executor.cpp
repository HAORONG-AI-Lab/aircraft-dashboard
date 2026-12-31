#include "executor.hpp"

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <vector>

namespace cmd_runner {

namespace {

void close_if_valid(int& fd) {
  if (fd >= 0) {
    close(fd);
    fd = -1;
  }
}

void append_capped(std::string& dst, const char* buf, ssize_t n, std::size_t cap) {
  if (n <= 0 || dst.size() >= cap) return;
  const std::size_t take = std::min(static_cast<std::size_t>(n), cap - dst.size());
  dst.append(buf, take);
}

}  // namespace

std::unordered_set<std::string> default_allowlist() {
  return {"date", "df", "echo", "hostname", "uname", "uptime", "whoami"};
}

bool is_safe_command_name(const std::string& cmd) {
  if (cmd.empty() || cmd.size() > 64) return false;
  for (unsigned char ch : cmd) {
    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                    (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
    if (!ok) return false;
  }
  return true;
}

const char* exec_status_label(const ExecResult& res) {
  return res.ok ? "success" : "failed";
}

ExecResult run_command_execvp(const std::string& command,
                              const std::vector<std::string>& args,
                              int timeout_ms,
                              std::size_t max_output_bytes) {
  const auto start = std::chrono::steady_clock::now();
  ExecResult res;

  int out_pipe[2] = {-1, -1};
  int err_pipe[2] = {-1, -1};
  if (pipe(out_pipe) != 0 || pipe(err_pipe) != 0) {
    close_if_valid(out_pipe[0]);
    close_if_valid(out_pipe[1]);
    close_if_valid(err_pipe[0]);
    close_if_valid(err_pipe[1]);
    res.error = "pipe creation failed";
    return res;
  }

  const pid_t pid = fork();
  if (pid < 0) {
    close_if_valid(out_pipe[0]);
    close_if_valid(out_pipe[1]);
    close_if_valid(err_pipe[0]);
    close_if_valid(err_pipe[1]);
    res.error = "fork failed";
    return res;
  }

  if (pid == 0) {
    dup2(out_pipe[1], STDOUT_FILENO);
    dup2(err_pipe[1], STDERR_FILENO);
    close_if_valid(out_pipe[0]);
    close_if_valid(out_pipe[1]);
    close_if_valid(err_pipe[0]);
    close_if_valid(err_pipe[1]);

    std::vector<char*> argv;
    argv.reserve(args.size() + 2);
    argv.push_back(const_cast<char*>(command.c_str()));
    for (const auto& a : args) {
      argv.push_back(const_cast<char*>(a.c_str()));
    }
    argv.push_back(nullptr);
    execvp(command.c_str(), argv.data());
    _exit(127);
  }

  close_if_valid(out_pipe[1]);
  close_if_valid(err_pipe[1]);

  bool timed_out = false;
  char buf[2048];
  while (out_pipe[0] >= 0 || err_pipe[0] >= 0) {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
    if (elapsed >= timeout_ms) {
      timed_out = true;
      kill(pid, SIGKILL);
      break;
    }

    struct pollfd pfds[2]{};
    nfds_t count = 0;
    if (out_pipe[0] >= 0) pfds[count++] = {out_pipe[0], POLLIN, 0};
    if (err_pipe[0] >= 0) pfds[count++] = {err_pipe[0], POLLIN, 0};

    const int wait_ms = static_cast<int>(std::min<long long>(200, timeout_ms - elapsed));
    const int prc = poll(pfds, count, wait_ms > 0 ? wait_ms : 1);
    if (prc <= 0) continue;

    for (nfds_t i = 0; i < count; ++i) {
      if ((pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0) continue;
      const ssize_t n = read(pfds[i].fd, buf, sizeof(buf));
      if (n <= 0) {
        if (pfds[i].fd == out_pipe[0]) close_if_valid(out_pipe[0]);
        if (pfds[i].fd == err_pipe[0]) close_if_valid(err_pipe[0]);
      } else if (pfds[i].fd == out_pipe[0]) {
        append_capped(res.stdout_data, buf, n, max_output_bytes);
      } else {
        append_capped(res.stderr_data, buf, n, max_output_bytes);
      }
    }
  }

  close_if_valid(out_pipe[0]);
  close_if_valid(err_pipe[0]);

  int status = 0;
  waitpid(pid, &status, 0);
  res.duration_ms = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - start)
          .count());

  if (timed_out) {
    res.ok = false;
    res.error = "timed out after " + std::to_string(timeout_ms) + "ms";
    return res;
  }

  if (WIFEXITED(status)) {
    res.has_exit_code = true;
    res.exit_code = WEXITSTATUS(status);
    res.ok = (res.exit_code == 0);
    if (!res.ok) {
      res.error = "exited with code " + std::to_string(res.exit_code);
    }
  } else {
    res.ok = false;
    res.error = "terminated by signal";
  }
  return res;
}

ExecResult run_allowlisted(const std::string& command,
                           const std::vector<std::string>& args,
                           const std::unordered_set<std::string>& allowlist,
                           int timeout_ms) {
  ExecResult res;
  if (!is_safe_command_name(command)) {
    res.error = "invalid command name";
    return res;
  }
  if (allowlist.find(command) == allowlist.end()) {
    res.error = "command '" + command + "' is not allowlisted";
    return res;
  }
  if (timeout_ms <= 0 || timeout_ms > 60000) {
    res.error = "invalid timeout_ms";
    return res;
  }
  return run_command_execvp(command, args, timeout_ms);
}

}  // namespace cmd_runner
