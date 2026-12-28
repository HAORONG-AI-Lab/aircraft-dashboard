#include "aircraft/log_crypto.hpp"
#include "aircraft/topics.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

TEST(LogCollectorCppTest, ValidatesLogRequestTopicAndReqId) {
  EXPECT_EQ(aircraft::parse_logs_request_target("aircraft/logs/request/local"), "local");
  EXPECT_FALSE(aircraft::parse_logs_request_target("aircraft/logs/request/+").has_value());
  EXPECT_FALSE(aircraft::is_safe_segment("../escape"));
  EXPECT_TRUE(aircraft::is_safe_segment("bundle-2026_01"));
}

TEST(LogCollectorCppTest, WritesAndDecryptsEncryptedBundleFile) {
  constexpr std::string_view kKey = "test-encryption-key-0123456789";
  const std::string report = "=== Aircraft System Log Bundle (C++20) ===\nreq_id: t1\n";
  const std::vector<std::uint8_t> plain(report.begin(), report.end());

  const auto enc = aircraft::encrypt_envelope(plain, kKey);
  ASSERT_TRUE(enc.ok) << enc.error;

  const fs::path tmp = fs::temp_directory_path() / "log_collector_cpp_gtest.log.enc";
  {
    std::ofstream out(tmp, std::ios::binary);
    ASSERT_TRUE(out.is_open());
    out.write(reinterpret_cast<const char*>(enc.data.data()),
              static_cast<std::streamsize>(enc.data.size()));
  }

  std::ifstream in(tmp, std::ios::binary);
  const std::vector<std::uint8_t> disk_blob((std::istreambuf_iterator<char>(in)),
                                            std::istreambuf_iterator<char>());
  fs::remove(tmp);

  ASSERT_GE(disk_blob.size(), aircraft::kAlgeHeaderLen + aircraft::kAlgeTagLen);
  EXPECT_EQ(disk_blob[0], 'A');
  EXPECT_EQ(disk_blob[1], 'L');
  EXPECT_EQ(disk_blob[2], 'G');
  EXPECT_EQ(disk_blob[3], 'E');

  const auto dec = aircraft::decrypt_envelope(disk_blob, kKey);
  ASSERT_TRUE(dec.ok) << dec.error;
  EXPECT_EQ(std::string(dec.data.begin(), dec.data.end()), report);
}
