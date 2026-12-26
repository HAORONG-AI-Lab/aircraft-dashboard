#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

struct mosquitto;
struct mosquitto_message;

namespace api {

struct MqttConfig {
  std::string host = "127.0.0.1";
  int port = 1883;
  std::string client_id = "drogon-dashboard-server";
  std::string topic_filter = "aircraft/#";
  int keepalive_sec = 30;
};

using MqttMessageCallback =
    std::function<void(const std::string& topic, const std::string& payload, int64_t updated_at_ms)>;

class MqttSubscriber final {
 public:
  MqttSubscriber(MqttConfig config, MqttMessageCallback on_message);
  ~MqttSubscriber();

  MqttSubscriber(const MqttSubscriber&) = delete;
  MqttSubscriber& operator=(const MqttSubscriber&) = delete;

  bool start();
  void stop();

  bool connected() const { return connected_.load(); }

 private:
  static void handle_connect(struct mosquitto* mosq, void* userdata, int rc);
  static void handle_disconnect(struct mosquitto* mosq, void* userdata, int rc);
  static void handle_message(struct mosquitto* mosq,
                             void* userdata,
                             const struct mosquitto_message* msg);

  MqttConfig config_;
  MqttMessageCallback on_message_;
  struct mosquitto* mosq_ = nullptr;
  std::atomic<bool> started_{false};
  std::atomic<bool> connected_{false};
};

}  // namespace api
