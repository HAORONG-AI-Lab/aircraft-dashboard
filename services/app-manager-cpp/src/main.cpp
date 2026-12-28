#include "aircraft/topics.hpp"
#include "policy.hpp"

#include <json/json.h>
#include <mosquitto.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

namespace {

std::atomic<bool> g_stop{false};

void handle_signal(int) {
  g_stop.store(true);
}

std::string json_stringify(const Json::Value& v) {
  Json::StreamWriterBuilder writer;
  writer["indentation"] = "";
  return Json::writeString(writer, v);
}

void publish_json(struct mosquitto* mosq,
                  const std::string& topic,
                  const Json::Value& body,
                  int qos,
                  bool retain) {
  const std::string payload = json_stringify(body);
  mosquitto_publish(mosq,
                    nullptr,
                    topic.c_str(),
                    static_cast<int>(payload.size()),
                    payload.data(),
                    qos,
                    retain);
}

struct AppContext {
  bool dry_run = false;
  std::string health_topic;
  std::map<std::string, std::string> states;
};

void publish_state(struct mosquitto* mosq, const AppContext& ctx) {
  Json::Value body;
  body["runtime"] = "cpp20";
  body["dry_run"] = ctx.dry_run;
  Json::Value services(Json::objectValue);
  for (const auto& [name, state] : ctx.states) {
    services[name] = state;
  }
  body["services"] = services;
  publish_json(mosq, std::string(aircraft::kAppsState), body, 1, true);
}

void on_connect(struct mosquitto* mosq, void* userdata, int rc) {
  auto* ctx = static_cast<AppContext*>(userdata);
  if (ctx == nullptr || rc != 0) return;
  mosquitto_subscribe(mosq, nullptr, std::string(aircraft::kAppsCmdFilter).c_str(), 1);
  Json::Value health;
  health["status"] = "online";
  health["runtime"] = "cpp20";
  health["dry_run"] = ctx->dry_run;
  publish_json(mosq, ctx->health_topic, health, 1, true);
  publish_state(mosq, *ctx);
}

void on_message(struct mosquitto* mosq,
                void* userdata,
                const struct mosquitto_message* msg) {
  auto* ctx = static_cast<AppContext*>(userdata);
  if (ctx == nullptr || msg == nullptr || msg->topic == nullptr || msg->payload == nullptr) {
    return;
  }
  const auto service = aircraft::parse_apps_cmd_service(msg->topic);
  if (!service.has_value()) return;

  Json::CharReaderBuilder builder;
  Json::Value req;
  std::string errs;
  std::istringstream iss(
      std::string(static_cast<const char*>(msg->payload), static_cast<std::size_t>(msg->payloadlen)));
  if (!Json::parseFromStream(builder, iss, &req, &errs) || !req["req_id"].isString() ||
      !req["action"].isString()) {
    return;
  }

  const std::string req_id = req["req_id"].asString();
  const std::string action = req["action"].asString();
  const std::string svc(*service);
  if (!aircraft::is_safe_segment(req_id)) return;

  const auto res = app_manager::execute_init_action(svc, action, ctx->dry_run);
  if (res.ok) {
    if (action == "start" || action == "restart") ctx->states[svc] = "running";
    else if (action == "stop") ctx->states[svc] = "stopped";
    publish_state(mosq, *ctx);
  }

  if (const auto ack_topic = aircraft::apps_ack_topic(req_id); ack_topic.has_value()) {
    Json::Value ack;
    ack["req_id"] = req_id;
    ack["service"] = svc;
    ack["action"] = action;
    ack["ok"] = res.ok;
    if (res.has_exit_code) ack["exit_code"] = res.exit_code;
    if (!res.output.empty()) ack["output"] = res.output;
    if (!res.error.empty()) ack["error"] = res.error;
    publish_json(mosq, *ack_topic, ack, 1, false);
  }
}

}  // namespace

int main(int argc, char* argv[]) {
  std::string host = "127.0.0.1";
  int port = 1883;
  AppContext ctx;
  for (const auto& svc : app_manager::managed_services()) {
    ctx.states[svc] = "unknown";
  }

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--mqtt-host" && i + 1 < argc) host = argv[++i];
    else if (arg == "--mqtt-port" && i + 1 < argc) port = std::atoi(argv[++i]);
    else if (arg == "--dry-run") ctx.dry_run = true;
  }

  const auto health_t = aircraft::health_topic("app-manager-cpp");
  if (!health_t.has_value()) return 1;
  ctx.health_topic = *health_t;

  std::signal(SIGINT, handle_signal);
  std::signal(SIGTERM, handle_signal);

  mosquitto_lib_init();
  struct mosquitto* mosq = mosquitto_new("aircraft-app-manager-cpp", true, &ctx);
  if (mosq == nullptr) {
    mosquitto_lib_cleanup();
    return 1;
  }

  constexpr const char* kWill = R"({"status":"offline","runtime":"cpp20"})";
  mosquitto_will_set(mosq, ctx.health_topic.c_str(), static_cast<int>(std::strlen(kWill)), kWill, 1, true);
  mosquitto_connect_callback_set(mosq, on_connect);
  mosquitto_message_callback_set(mosq, on_message);
  mosquitto_reconnect_delay_set(mosq, 1, 15, true);

  if (mosquitto_connect(mosq, host.c_str(), port, 30) != MOSQ_ERR_SUCCESS) {
    mosquitto_connect_async(mosq, host.c_str(), port, 30);
  }
  mosquitto_loop_start(mosq);

  while (!g_stop.load()) {
    mosquitto_loop_misc(mosq);
    pause();
  }

  mosquitto_disconnect(mosq);
  mosquitto_loop_stop(mosq, true);
  mosquitto_destroy(mosq);
  mosquitto_lib_cleanup();
  return 0;
}
