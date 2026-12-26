#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace api {

struct TopicSnapshot {
  std::string topic;
  std::string payload;
  int64_t updated_at_ms = 0;
};

class TopicCache final {
 public:
  static constexpr size_t kMaxTopics = 1024;

  static TopicCache& instance() {
    static TopicCache cache;
    return cache;
  }

  static bool is_valid_topic(std::string_view topic) {
    if (topic.empty() || topic.size() > 256) return false;
    if (topic.find("..") != std::string_view::npos) return false;
    for (unsigned char ch : topic) {
      if (ch < 0x20 || ch == 0x7f) return false;
    }
    return true;
  }

  /** Default-deny allowlist for external products reading MQTT snapshots. */
  static bool is_external_allowed_topic(std::string_view topic) {
    if (!is_valid_topic(topic)) return false;
    constexpr std::string_view kAllowedPrefixes[] = {
        "aircraft/a429/",
        "aircraft/host/",
        "aircraft/telemetry/",
    };
    for (const auto prefix : kAllowedPrefixes) {
      if (topic.substr(0, prefix.size()) == prefix && topic.size() > prefix.size()) {
        return true;
      }
    }
    return false;
  }

  bool set(std::string_view topic, std::string_view payload, int64_t updated_at_ms) {
    if (!is_valid_topic(topic)) return false;
    std::scoped_lock lock(mu_);
    const std::string key(topic);
    if (entries_.find(key) == entries_.end() && entries_.size() >= kMaxTopics) {
      return false;
    }
    entries_.insert_or_assign(key, TopicSnapshot{key, std::string(payload), updated_at_ms});
    return true;
  }

  std::optional<TopicSnapshot> get(std::string_view topic) const {
    if (!is_valid_topic(topic)) return std::nullopt;
    std::scoped_lock lock(mu_);
    const auto it = entries_.find(std::string(topic));
    if (it == entries_.end()) return std::nullopt;
    return it->second;
  }

  std::vector<std::string> list_topics() const {
    std::scoped_lock lock(mu_);
    std::vector<std::string> keys;
    keys.reserve(entries_.size());
    for (const auto& [k, _] : entries_) {
      keys.push_back(k);
    }
    return keys;
  }

  void clear() {
    std::scoped_lock lock(mu_);
    entries_.clear();
  }

 private:
  mutable std::mutex mu_;
  std::unordered_map<std::string, TopicSnapshot> entries_;
};

}  // namespace api
