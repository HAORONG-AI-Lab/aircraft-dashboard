#include "filters/AuthUtils.h"

#include <gtest/gtest.h>

TEST(AuthUtilsTest, ConstantTimeEqualMatchesIdenticalTokens) {
  EXPECT_TRUE(api::constant_time_equal("secret-token-123", "secret-token-123"));
  EXPECT_TRUE(api::constant_time_equal("", ""));
}

TEST(AuthUtilsTest, ConstantTimeEqualRejectsMismatchAndLengthDiff) {
  EXPECT_FALSE(api::constant_time_equal("secret-token-123", "secret-token-124"));
  EXPECT_FALSE(api::constant_time_equal("short", "longer-token"));
  EXPECT_FALSE(api::constant_time_equal("", "non-empty"));
}
