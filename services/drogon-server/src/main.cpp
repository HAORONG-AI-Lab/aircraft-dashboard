#include "controllers/WsController.h"
#include "mqtt/MqttSubscriber.h"

#include <drogon/drogon.h>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

bool mqtt_enabled_from_env() {
  const char* val = std::getenv("MQTT_ENABLED");
  if (val == nullptr || val[0] == '\0') {
    return true;
  }
  const std::string_view sv(val);
  return sv != "0" && sv != "false" && sv != "FALSE";
}

int parse_port_env(const char* name, int fallback) {
  const char* val = std::getenv(name);
  if (val == nullptr || val[0] == '\0') {
    return fallback;
  }
  char* end = nullptr;
  const long parsed = std::strtol(val, &end, 10);
  if (end == val || *end != '\0' || parsed <= 0 || parsed > 65535) {
    return fallback;
  }
  return static_cast<int>(parsed);
}

}  // namespace

int main(int argc, char* argv[]) {
  const char* cfg_env = std::getenv("DROGON_CONFIG");
  std::string cfg_path = (argc > 1) ? argv[1] : (cfg_env ? cfg_env : "config.json");

  if (!std::filesystem::exists(cfg_path)) {
    LOG_ERROR << "Config file not found: " << cfg_path;
    return 1;
  }

  api::MqttConfig mqtt_cfg;
  if (const char* host = std::getenv("MQTT_HOST"); host != nullptr && host[0] != '\0') {
    mqtt_cfg.host = host;
  }
  mqtt_cfg.port = parse_port_env("MQTT_PORT", 1883);
  if (const char* client_id = std::getenv("MQTT_CLIENT_ID");
      client_id != nullptr && client_id[0] != '\0') {
    mqtt_cfg.client_id = client_id;
  }

  api::MqttSubscriber mqtt(mqtt_cfg, &api::WsController::broadcast);
  if (mqtt_enabled_from_env()) {
    mqtt.start();
  } else {
    LOG_INFO << "MQTT subscriber disabled via MQTT_ENABLED";
  }

  LOG_INFO << "Loading Drogon config from " << cfg_path;
  drogon::app().loadConfigFile(cfg_path).run();
  mqtt.stop();
  return 0;
}
