#include "state/TopicCache.h"

#include <gtest/gtest.h>

TEST(TopicCacheTest, StoresLooksUpAndListsTopics) {
  api::TopicCache cache;
  EXPECT_TRUE(cache.set("aircraft/a429/204", R"({"alt_ft":18400})", 1000));
  EXPECT_TRUE(cache.set("aircraft/uci/state/lights", R"({"name":"lights"})", 2000));

  const auto snap = cache.get("aircraft/a429/204");
  ASSERT_TRUE(snap.has_value());
  EXPECT_EQ(snap->payload, R"({"alt_ft":18400})");
  EXPECT_EQ(snap->updated_at_ms, 1000);

  EXPECT_FALSE(cache.get("aircraft/missing").has_value());
  EXPECT_EQ(cache.list_topics().size(), 2U);
}

TEST(TopicCacheTest, RejectsInvalidTopics) {
  api::TopicCache cache;
  EXPECT_FALSE(cache.set("", "x", 1));
  EXPECT_FALSE(cache.set("aircraft/../secret", "x", 1));
  EXPECT_FALSE(cache.set("aircraft/bad\ntopic", "x", 1));
  EXPECT_FALSE(cache.get("aircraft/../secret").has_value());
}

TEST(TopicCacheTest, AllowlistBlocksSensitiveTopics) {
  EXPECT_TRUE(api::TopicCache::is_external_allowed_topic("aircraft/a429/204"));
  EXPECT_TRUE(api::TopicCache::is_external_allowed_topic("aircraft/host/thermal"));
  EXPECT_TRUE(api::TopicCache::is_external_allowed_topic("aircraft/telemetry/gps"));

  EXPECT_FALSE(api::TopicCache::is_external_allowed_topic("aircraft/a429/"));
  EXPECT_FALSE(api::TopicCache::is_external_allowed_topic("aircraft/uci/state/wireless"));
  EXPECT_FALSE(api::TopicCache::is_external_allowed_topic("aircraft/uci/cmd/system/system"));
  EXPECT_FALSE(api::TopicCache::is_external_allowed_topic("aircraft/auth/tokens"));
  EXPECT_FALSE(api::TopicCache::is_external_allowed_topic("other/topic"));
}
