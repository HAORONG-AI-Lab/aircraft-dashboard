#include "aircraft/log_crypto.hpp"
#include "aircraft/topics.hpp"

#include <json/json.h>
#include <mosquitto.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

std::atomic<bool> g_stop{false};

void handle_signal(int) {
  g_stop.store(true);
}

std::string capture_execvp(const char* prog, const std::vector<const char*>& args) {
  int pfd[2] = {-1, -1};
  if (pipe(pfd) != 0) return "<pipe error>";
  const pid_t pid = fork();
  if (pid < 0) {
    close(pfd[0]);
    close(pfd[1]);
    return "<fork error>";
  }
  if (pid == 0) {
    dup2(pfd[1], STDOUT_FILENO);
    close(pfd[0]);
    close(pfd[1]);
    std::vector<char*> argv;
    argv.reserve(args.size() + 2);
    argv.push_back(const_cast<char*>(prog));
    for (const char* a : args) {
      argv.push_back(const_cast<char*>(a));
    }
    argv.push_back(nullptr);
    execvp(prog, argv.data());
    _exit(127);
  }
  close(pfd[1]);
  std::string out;
  char buf[2048];
  while (true) {
    const ssize_t n = read(pfd[0], buf, sizeof(buf));
    if (n <= 0) break;
    if (out.size() < 64 * 1024) {
      out.append(buf, static_cast<std::size_t>(n));
    }
  }
  close(pfd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) {
    out.pop_back();
  }
  return out;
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
  std::string target = "local";
  std::string req_topic;
  std::string health_topic;
  fs::path output_dir = "data/logs";
  std::string encrypt_key;
};

void on_connect(struct mosquitto* mosq, void* userdata, int rc) {
  auto* ctx = static_cast<AppContext*>(userdata);
  if (ctx == nullptr || rc != 0) return;
  mosquitto_subscribe(mosq, nullptr, ctx->req_topic.c_str(), 1);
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
  const auto target = aircraft::parse_logs_request_target(msg->topic);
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

  const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::system_clock::now().time_since_epoch())
                          .count();

  std::ostringstream report;
  report << "=== Aircraft System Log Bundle (C++20) ===\n"
         << "generated_at_ms: " << now_ms << "\n"
         << "req_id: " << req_id << "\n"
         << "target: " << ctx->target << "\n\n"
         << "--- uname -a ---\n" << capture_execvp("uname", {"-a"}) << "\n\n"
         << "--- uptime ---\n" << capture_execvp("uptime", {}) << "\n\n"
         << "--- df -h ---\n" << capture_execvp("df", {"-h"}) << "\n";

  const std::string text = report.str();
  const std::vector<std::uint8_t> plain(text.begin(), text.end());
  const auto enc = aircraft::encrypt_envelope(plain, ctx->encrypt_key);

  const auto ready_topic = aircraft::logs_ready_topic(req_id);
  if (!ready_topic.has_value()) return;

  Json::Value body;
  body["req_id"] = req_id;
  body["target"] = ctx->target;
  body["compressed"] = false;
  if (!enc.ok) {
    body["ok"] = false;
    body["encrypted"] = false;
    body["size_bytes"] = 0;
    body["error"] = enc.error;
    publish_json(mosq, *ready_topic, body, 1, false);
    return;
  }

  std::error_code ec;
  fs::create_directories(ctx->output_dir, ec);
  const std::string filename = "system-logs-" + req_id + ".log.enc";
  std::ofstream out(ctx->output_dir / filename, std::ios::binary);
  if (!out.is_open()) {
    body["ok"] = false;
    body["encrypted"] = false;
    body["size_bytes"] = 0;
    body["error"] = "failed to write encrypted log file";
    publish_json(mosq, *ready_topic, body, 1, false);
    return;
  }
  out.write(reinterpret_cast<const char*>(enc.data.data()),
            static_cast<std::streamsize>(enc.data.size()));
  out.close();

  body["ok"] = true;
  body["encrypted"] = true;
  body["filename"] = filename;
  body["size_bytes"] = static_cast<Json::UInt64>(enc.data.size());
  publish_json(mosq, *ready_topic, body, 1, false);
}

int run_decrypt_cli(const fs::path& input_path, const std::string& key) {
  std::ifstream in(input_path, std::ios::binary);
  if (!in.is_open()) {
    std::cerr << "failed to open " << input_path << '\n';
    return 1;
  }
  const std::vector<std::uint8_t> blob((std::istreambuf_iterator<char>(in)),
                                       std::istreambuf_iterator<char>());
  const auto dec = aircraft::decrypt_envelope(blob, key);
  if (!dec.ok) {
    std::cerr << "decrypt failed: " << dec.error << '\n';
    return 1;
  }
  std::cout.write(reinterpret_cast<const char*>(dec.data.data()),
                  static_cast<std::streamsize>(dec.data.size()));
  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  std::string host = "127.0.0.1";
  int port = 1883;
  std::string decrypt_path;
  AppContext ctx;
  if (const char* env_key = std::getenv("LOG_ENCRYPTION_KEY"); env_key != nullptr) {
    ctx.encrypt_key = env_key;
  }

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--mqtt-host" && i + 1 < argc) host = argv[++i];
    else if (arg == "--mqtt-port" && i + 1 < argc) port = std::atoi(argv[++i]);
    else if (arg == "--target" && i + 1 < argc) ctx.target = argv[++i];
    else if (arg == "--output-dir" && i + 1 < argc) ctx.output_dir = argv[++i];
    else if (arg == "--encrypt-key" && i + 1 < argc) ctx.encrypt_key = argv[++i];
    else if (arg == "--decrypt" && i + 1 < argc) decrypt_path = argv[++i];
  }

  if (!aircraft::validate_passphrase(ctx.encrypt_key)) {
    std::cerr << "LOG_ENCRYPTION_KEY / --encrypt-key must be at least 16 characters\n";
    return 1;
  }

  if (!decrypt_path.empty()) {
    return run_decrypt_cli(decrypt_path, ctx.encrypt_key);
  }

  const auto req_t = aircraft::logs_request_topic(ctx.target);
  const auto health_t = aircraft::health_topic("log-collector-cpp");
  if (!req_t.has_value() || !health_t.has_value()) {
    std::cerr << "invalid --target: " << ctx.target << '\n';
    return 1;
  }
  ctx.req_topic = *req_t;
  ctx.health_topic = *health_t;

  std::signal(SIGINT, handle_signal);
  std::signal(SIGTERM, handle_signal);

  mosquitto_lib_init();
  const std::string client_id = "aircraft-log-collector-cpp-" + ctx.target;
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
