#include "executor.hpp"

#include <gtest/gtest.h>

TEST(CmdRunnerExecutorTest, ExecutesAllowlistedWithoutShellExpansion) {
  const auto allow = cmd_runner::default_allowlist();
  const auto res = cmd_runner::run_allowlisted("echo", {"hello", "$(whoami)"}, allow, 2000);
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_STREQ(cmd_runner::exec_status_label(res), "success");
  EXPECT_TRUE(res.has_exit_code);
  EXPECT_EQ(res.exit_code, 0);
  EXPECT_EQ(res.stdout_data, "hello $(whoami)\n");
}

TEST(CmdRunnerExecutorTest, RejectsDisallowedCommand) {
  const auto allow = cmd_runner::default_allowlist();
  const auto res = cmd_runner::run_allowlisted("rm", {"-rf", "/"}, allow, 2000);
  EXPECT_FALSE(res.ok);
  EXPECT_STREQ(cmd_runner::exec_status_label(res), "failed");
  EXPECT_NE(res.error.find("not allowlisted"), std::string::npos);
}

TEST(CmdRunnerExecutorTest, RejectsShellPathInjection) {
  auto allow = cmd_runner::default_allowlist();
  allow.insert("/bin/sh");
  const auto res = cmd_runner::run_allowlisted("/bin/sh", {"-c", "echo pwned"}, allow, 2000);
  EXPECT_FALSE(res.ok);
  EXPECT_NE(res.error.find("invalid command name"), std::string::npos);
}

TEST(CmdRunnerExecutorTest, EnforcesTimeout) {
  auto allow = cmd_runner::default_allowlist();
  allow.insert("sleep");
  const auto res = cmd_runner::run_allowlisted("sleep", {"5"}, allow, 150);
  EXPECT_FALSE(res.ok);
  EXPECT_NE(res.error.find("timed out"), std::string::npos);
}
