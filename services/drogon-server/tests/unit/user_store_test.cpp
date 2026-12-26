#include "auth/UserStore.h"

#include <gtest/gtest.h>

TEST(UserStoreTest, CreateVerifyAndRejectDuplicateUsers) {
  api::UserStore store(":memory:");
  ASSERT_TRUE(store.is_open());

  EXPECT_EQ(store.create_user("ab", "strongpass1"), api::CreateUserStatus::InvalidInput);
  EXPECT_EQ(store.create_user("alice", "short"), api::CreateUserStatus::InvalidInput);

  EXPECT_EQ(store.create_user("alice", "correct-horse-battery", "engineer"),
            api::CreateUserStatus::Created);
  EXPECT_EQ(store.create_user("alice", "different-password", "user"),
            api::CreateUserStatus::AlreadyExists);

  const auto ok = store.verify_login("alice", "correct-horse-battery");
  ASSERT_TRUE(ok.has_value());
  EXPECT_EQ(ok->username, "alice");
  EXPECT_EQ(ok->role, "engineer");

  EXPECT_FALSE(store.verify_login("alice", "wrong-password").has_value());
  EXPECT_FALSE(store.verify_login("bob", "correct-horse-battery").has_value());
}
