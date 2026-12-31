#include "aircraft/log_crypto.hpp"
#include "aircraft/topics.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(AircraftTopicsTest, BuildsAndParsesTopics) {
  EXPECT_EQ(aircraft::health_topic("cmd-runner"), "aircraft/system/health/cmd-runner");
  EXPECT_EQ(aircraft::uci_cmd_topic("system", "system:system:@0"),
            "aircraft/uci/cmd/system/system:system:@0");
  EXPECT_EQ(aircraft::cmd_exec_topic("local"), "aircraft/cmd/exec/local");
  EXPECT_EQ(aircraft::cmd_output_topic("r1"), "aircraft/cmd/output/r1");
  EXPECT_EQ(aircraft::cmd_result_topic("r1"), "aircraft/cmd/result/r1");
  EXPECT_EQ(aircraft::cmd_status_topic("r1"), "aircraft/cmd/status/r1");
  EXPECT_EQ(aircraft::logs_request_topic("pi-1"), "aircraft/logs/request/pi-1");
  EXPECT_EQ(aircraft::logs_ready_topic("log-1"), "aircraft/logs/ready/log-1");
  EXPECT_EQ(aircraft::parse_cmd_exec_target("aircraft/cmd/exec/pi-1"), "pi-1");
  EXPECT_EQ(aircraft::parse_logs_request_target("aircraft/logs/request/local"), "local");
}

TEST(AircraftTopicsTest, RejectsWildcardsAndTraversal) {
  EXPECT_FALSE(aircraft::cmd_exec_topic("+").has_value());
  EXPECT_FALSE(aircraft::cmd_exec_topic("#").has_value());
  EXPECT_FALSE(aircraft::logs_request_topic("../evil").has_value());
  EXPECT_FALSE(aircraft::parse_cmd_exec_target("aircraft/cmd/exec/a/b").has_value());
  EXPECT_FALSE(aircraft::is_external_allowed_topic("aircraft/uci/state/wireless"));
  EXPECT_TRUE(aircraft::is_external_allowed_topic("aircraft/telemetry/flight"));
}

TEST(LogCryptoTest, RoundTripEncryptAndDecrypt) {
  const std::string text = "sensitive avionics payload";
  const std::vector<std::uint8_t> plain(text.begin(), text.end());
  constexpr std::string_view kKey = "test-encryption-key-0123456789";

  const auto enc = aircraft::encrypt_envelope(plain, kKey);
  ASSERT_TRUE(enc.ok) << enc.error;
  ASSERT_GE(enc.data.size(), aircraft::kAlgeHeaderLen + aircraft::kAlgeTagLen);
  EXPECT_EQ(enc.data[0], 'A');
  EXPECT_EQ(enc.data[1], 'L');
  EXPECT_EQ(enc.data[2], 'G');
  EXPECT_EQ(enc.data[3], 'E');
  EXPECT_EQ(enc.data[4], aircraft::kAlgeVersion);

  const auto dec = aircraft::decrypt_envelope(enc.data, kKey);
  ASSERT_TRUE(dec.ok) << dec.error;
  EXPECT_EQ(dec.data, plain);
}

TEST(LogCryptoTest, RejectsWrongKeyTamperedDataAndShortKey) {
  const std::vector<std::uint8_t> plain{'h', 'i'};
  constexpr std::string_view kKey = "test-encryption-key-0123456789";

  EXPECT_FALSE(aircraft::encrypt_envelope(plain, "short").ok);

  auto enc = aircraft::encrypt_envelope(plain, kKey);
  ASSERT_TRUE(enc.ok);
  EXPECT_FALSE(aircraft::decrypt_envelope(enc.data, "wrong-encryption-key-0123456").ok);

  auto tampered_ct = enc.data;
  tampered_ct.back() ^= 0xFF;
  EXPECT_FALSE(aircraft::decrypt_envelope(tampered_ct, kKey).ok);

  auto tampered_hdr = enc.data;
  tampered_hdr[6] ^= 0x01;
  EXPECT_FALSE(aircraft::decrypt_envelope(tampered_hdr, kKey).ok);
}
