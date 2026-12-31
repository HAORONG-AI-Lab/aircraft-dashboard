#include "aircraft/topics.hpp"
#include "executor.hpp"

#include <json/json.h>
#include <mosquitto.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

std::atomic<bool> g_stop{false};

void handle_signal(int) {
  g_stop.store(true);
}

struct AppContext {
  std::string target = "local";
  std::string exec_topic;
  std::string health_topic;
  std::unordered_set<std::string> allowlist;
};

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
  const int rc = mosquitto_publish(mosq,
                                   nullptr,
                                   topic.c_str(),
                                   static_cast<int>(payload.size()),
                                   payload.data(),
                                   qos,
                                   retain);
  if (rc != MOSQ_ERR_SUCCESS) {
    std::cerr << "mqtt publish failed topic=" << topic << " rc=" << rc << '\n';
  }
}

void publish_exec_status(struct mosquitto* mosq,
                         const AppContext& ctx,
                         const std::string& req_id,
                         const std::string& command,
                         const cmd_runner::ExecResult& res) {
  Json::Value body;
  body["req_id"] = req_id;
  body["target"] = ctx.target;
  body["command"] = command;
  body["status"] = cmd_runner::exec_status_label(res);
  body["ok"] = res.ok;
  if (res.has_exit_code) {
    body["exit_code"] = res.exit_code;
  } else {
    body["exit_code"] = Json::nullValue;
  }
  if (!res.error.empty()) {
    body["error"] = res.error;
  }
  body["duration_ms"] = static_cast<Json::UInt64>(res.duration_ms);

  if (const auto res_topic = aircraft::cmd_result_topic(req_id); res_topic.has_value()) {
    publish_json(mosq, *res_topic, body, 1, false);
  }
  if (const auto status_topic = aircraft::cmd_status_topic(req_id); status_topic.has_value()) {
    publish_json(mosq, *status_topic, body, 1, false);
  }
}

void on_connect(struct mosquitto* mosq, void* userdata, int rc) {
  auto* ctx = static_cast<AppContext*>(userdata);
  if (ctx == nullptr || rc != 0) return;
  mosquitto_subscribe(mosq, nullptr, ctx->exec_topic.c_str(), 1);
  Json::Value health;
  health["status"] = "online";
  health["target"] = ctx->target;
  health["runtime"] = "cpp20";
  publish_json(mosq, ctx->health_topic, health, 1, true);
}

void on_message(struct mosquitto* mosq,
                void* userdata,
                const struct mosquitto_message* msg) {
  auto* ctx = static_cast<AppContext*>(userdata);
  if (ctx == nullptr || msg == nullptr || msg->topic == nullptr || msg->payload == nullptr) {
    return;
  }
  const auto target = aircraft::parse_cmd_exec_target(msg->topic);
  if (!target.has_value() || *target != ctx->target) return;

  Json::CharReaderBuilder builder;
  Json::Value req;
  std::string errs;
  std::istringstream iss(
      std::string(static_cast<const char*>(msg->payload), static_cast<std::size_t>(msg->payloadlen)));
  if (!Json::parseFromStream(builder, iss, &req, &errs) || !req["req_id"].isString()) {
    return;
  }

  const std::string req_id = req["req_id"].asString();
  if (!aircraft::is_safe_segment(req_id)) return;

  if (!req["command"].isString()) {
    cmd_runner::ExecResult err_res;
    err_res.error = "missing or invalid command field";
    publish_exec_status(mosq, *ctx, req_id, "", err_res);
    return;
  }
  const std::string command = req["command"].asString();

  std::vector<std::string> args;
  if (req.isMember("args")) {
    if (!req["args"].isArray()) {
      cmd_runner::ExecResult err_res;
      err_res.error = "args must be an array of strings";
      publish_exec_status(mosq, *ctx, req_id, command, err_res);
      return;
    }
    for (const auto& item : req["args"]) {
      if (!item.isString()) {
        cmd_runner::ExecResult err_res;
        err_res.error = "args entries must be strings";
        publish_exec_status(mosq, *ctx, req_id, command, err_res);
        return;
      }
      if (args.size() >= 32) {
        cmd_runner::ExecResult err_res;
        err_res.error = "too many arguments (max 32)";
        publish_exec_status(mosq, *ctx, req_id, command, err_res);
        return;
      }
      args.push_back(item.asString());
    }
  }

  int timeout_ms = 10000;
  if (req.isMember("timeout_ms")) {
    if (!req["timeout_ms"].isInt()) {
      cmd_runner::ExecResult err_res;
      err_res.error = "timeout_ms must be an integer";
      publish_exec_status(mosq, *ctx, req_id, command, err_res);
      return;
    }
    timeout_ms = req["timeout_ms"].asInt();
  }

  const auto res = cmd_runner::run_allowlisted(command, args, ctx->allowlist, timeout_ms);

  if (const auto out_topic = aircraft::cmd_output_topic(req_id); out_topic.has_value()) {
    if (!res.stdout_data.empty()) {
      Json::Value out;
      out["req_id"] = req_id;
      out["stream"] = "stdout";
      out["data"] = res.stdout_data;
      publish_json(mosq, *out_topic, out, 0, false);
    }
    if (!res.stderr_data.empty()) {
      Json::Value out;
      out["req_id"] = req_id;
      out["stream"] = "stderr";
      out["data"] = res.stderr_data;
      publish_json(mosq, *out_topic, out, 0, false);
    }
  }

  publish_exec_status(mosq, *ctx, req_id, command, res);
}

}  // namespace

int main(int argc, char* argv[]) {
  std::string host = "127.0.0.1";
  int port = 1883;
  AppContext ctx;
  ctx.allowlist = cmd_runner::default_allowlist();

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--mqtt-host" && i + 1 < argc) host = argv[++i];
    else if (arg == "--mqtt-port" && i + 1 < argc) port = std::atoi(argv[++i]);
    else if (arg == "--target" && i + 1 < argc) ctx.target = argv[++i];
    else if (arg == "--allow" && i + 1 < argc) ctx.allowlist.insert(argv[++i]);
  }

  const auto exec_t = aircraft::cmd_exec_topic(ctx.target);
  const auto health_t = aircraft::health_topic("cmd-runner-cpp");
  if (!exec_t.has_value() || !health_t.has_value()) {
    std::cerr << "invalid --target: " << ctx.target << '\n';
    return 1;
  }
  ctx.exec_topic = *exec_t;
  ctx.health_topic = *health_t;

  std::signal(SIGINT, handle_signal);
  std::signal(SIGTERM, handle_signal);

  mosquitto_lib_init();
  const std::string client_id = "aircraft-cmd-runner-cpp-" + ctx.target;
  struct mosquitto* mosq = mosquitto_new(client_id.c_str(), true, &ctx);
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
