#include "mqtt/UciPublishValidator.h"

#include <gtest/gtest.h>

TEST(UciPublishValidatorTest, AcceptsValidNonRetainedCommand) {
  const auto res = api::UciPublishValidator::validate(
      "aircraft/uci/cmd/system/system:system:@0", "set", false, 64);
  EXPECT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(res.error.empty());
}

TEST(UciPublishValidatorTest, RejectsRetainedCommand) {
  const auto res = api::UciPublishValidator::validate(
      "aircraft/uci/cmd/network/lan", "set", true, 32);
  EXPECT_FALSE(res.ok);
  EXPECT_NE(res.error.find("retained=false"), std::string::npos);
}

TEST(UciPublishValidatorTest, RejectsWrongPrefixAndExtraSegments) {
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/state/system", "set", false, 32)
                   .ok);
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/system", "set", false, 32)
                   .ok);
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/system/a/b", "set", false, 32)
                   .ok);
}

TEST(UciPublishValidatorTest, RejectsDisallowedPackageAndWildcardSection) {
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/dropbear/main", "set", false, 32)
                   .ok);
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/system/+", "set", false, 32)
                   .ok);
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/system/#", "set", false, 32)
                   .ok);
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/system/..foo", "set", false, 32)
                   .ok);
}

TEST(UciPublishValidatorTest, RejectsInvalidOpAndPayloadBounds) {
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/firewall/defaults", "exec", false, 32)
                   .ok);
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/firewall/defaults", "delete", false, 0)
                   .ok);
  EXPECT_FALSE(api::UciPublishValidator::validate(
                   "aircraft/uci/cmd/firewall/defaults",
                   "create",
                   false,
                   api::UciPublishValidator::kMaxPayloadBytes + 1)
                   .ok);
}
