#include "aircraft/topics.hpp"
#include "policy.hpp"

#include <gtest/gtest.h>

TEST(AppManagerPolicyTest, AllowsManagedServicesAndValidActions) {
  for (const auto& svc : {"a429-sim", "cmd-runner", "log-collector", "mqtt-uci-server"}) {
    for (const auto& act : {"start", "stop", "restart", "status"}) {
      const auto decision = app_manager::validate_app_command(svc, act);
      EXPECT_TRUE(decision.ok) << svc << " " << act << ": " << decision.error;
    }
  }
}

TEST(AppManagerPolicyTest, BlocksProtectedControlPlaneServices) {
  for (const auto& svc : {"mosquitto", "dashboard-server", "app-manager", "app-manager-cpp"}) {
    const auto decision = app_manager::validate_app_command(svc, "stop");
    EXPECT_FALSE(decision.ok) << svc;
    EXPECT_NE(decision.error.find("protected"), std::string::npos);
  }
}

TEST(AppManagerPolicyTest, RejectsUnknownServiceAndAction) {
  EXPECT_FALSE(app_manager::validate_app_command("nginx", "restart").ok);
  EXPECT_FALSE(app_manager::validate_app_command("../etc", "restart").ok);
  EXPECT_FALSE(app_manager::validate_app_command("a429-sim", "kill").ok);
  EXPECT_FALSE(app_manager::validate_app_command("a429-sim", "reload").ok);
}

TEST(AppManagerPolicyTest, DryRunExecutesWithoutTouchingInitScripts) {
  const auto res = app_manager::execute_init_action("a429-sim", "restart", true);
  EXPECT_TRUE(res.ok) << res.error;
  EXPECT_EQ(res.exit_code, 0);
  EXPECT_EQ(res.output, "dry-run: /etc/init.d/a429-sim restart");

  const auto blocked = app_manager::execute_init_action("mosquitto", "stop", true);
  EXPECT_FALSE(blocked.ok);
}

TEST(AppManagerTopicsTest, BuildsAndParsesAppTopics) {
  EXPECT_EQ(aircraft::apps_cmd_topic("a429-sim"), "aircraft/apps/cmd/a429-sim");
  EXPECT_EQ(aircraft::apps_ack_topic("req-9"), "aircraft/apps/ack/req-9");
  EXPECT_EQ(aircraft::parse_apps_cmd_service("aircraft/apps/cmd/cmd-runner"), "cmd-runner");
  EXPECT_FALSE(aircraft::parse_apps_cmd_service("aircraft/apps/cmd/+").has_value());
}
