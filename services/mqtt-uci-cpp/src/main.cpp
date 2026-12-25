#include "uci.hpp"

#include <mosquitto.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace fs = std::filesystem;

std::atomic<bool> g_running{true};

void handle_signal(int) {
    g_running.store(false);
}

struct UciCommand {
    std::string req_id;
    std::string op;
    std::string section_type;
    std::optional<std::string> name;
    std::string section_id;
    std::string actor;
    std::map<std::string, std::string> options;
    std::optional<std::map<std::string, std::vector<std::string>>> lists;
    bool has_explicit_options = false;
};

class JsonCursor {
public:
    explicit JsonCursor(const std::string& s) : s_(s) {}

    void skip_ws() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }

    char peek() {
        skip_ws();
        return i_ < s_.size() ? s_[i_] : '\0';
    }

    bool consume(char c) {
        skip_ws();
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }

    std::optional<std::string> read_string() {
        skip_ws();
        if (i_ >= s_.size() || s_[i_] != '"') return std::nullopt;
        ++i_;
        std::string out;
        while (i_ < s_.size() && s_[i_] != '"') {
            if (s_[i_] == '\\' && i_ + 1 < s_.size()) {
                char esc = s_[++i_];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
                ++i_;
            } else {
                out.push_back(s_[i_++]);
            }
        }
        if (i_ >= s_.size() || s_[i_] != '"') return std::nullopt;
        ++i_;
        return out;
    }

    std::string read_scalar_raw() {
        skip_ws();
        size_t start = i_;
        while (i_ < s_.size() && s_[i_] != ',' && s_[i_] != '}' && s_[i_] != ']') ++i_;
        std::string raw = s_.substr(start, i_ - start);
        while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) {
            raw.pop_back();
        }
        return raw;
    }

    void skip_value() {
        char c = peek();
        if (c == '"') {
            (void)read_string();
        } else if (c == '{' || c == '[') {
            char open = c;
            char close = (open == '{') ? '}' : ']';
            int depth = 1;
            ++i_;
            while (i_ < s_.size() && depth > 0) {
                if (s_[i_] == '"') {
                    (void)read_string();
                    continue;
                }
                if (s_[i_] == open) ++depth;
                else if (s_[i_] == close) --depth;
                ++i_;
            }
        } else {
            (void)read_scalar_raw();
        }
    }

    std::map<std::string, std::string> read_string_map() {
        std::map<std::string, std::string> result;
        if (!consume('{')) return result;
        while (i_ < s_.size()) {
            if (consume('}')) break;
            if (consume(',')) continue;
            auto key = read_string();
            if (!key || !consume(':')) break;
            char c = peek();
            if (c == '"') {
                if (auto val = read_string()) result[*key] = *val;
            } else if (c == '{' || c == '[') {
                skip_value();
            } else {
                std::string raw = read_scalar_raw();
                if (!raw.empty() && raw != "null") result[*key] = raw;
            }
        }
        return result;
    }

    std::map<std::string, std::vector<std::string>> read_lists_map() {
        std::map<std::string, std::vector<std::string>> result;
        if (!consume('{')) return result;
        while (i_ < s_.size()) {
            if (consume('}')) break;
            if (consume(',')) continue;
            auto key = read_string();
            if (!key || !consume(':')) break;
            if (consume('[')) {
                std::vector<std::string> items;
                while (i_ < s_.size()) {
                    if (consume(']')) break;
                    if (consume(',')) continue;
                    char c = peek();
                    if (c == '"') {
                        if (auto val = read_string()) items.push_back(*val);
                    } else if (c == '{' || c == '[') {
                        skip_value();
                    } else {
                        std::string raw = read_scalar_raw();
                        if (!raw.empty() && raw != "null") items.push_back(raw);
                    }
                }
                result[*key] = std::move(items);
            } else {
                skip_value();
            }
        }
        return result;
    }

    size_t pos() const { return i_; }
    size_t size() const { return s_.size(); }

private:
    const std::string& s_;
    size_t i_ = 0;
};

UciCommand parse_uci_command(const std::string& payload) {
    UciCommand cmd;
    JsonCursor cur(payload);
    if (!cur.consume('{')) return cmd;

    while (cur.pos() < cur.size()) {
        if (cur.consume('}')) break;
        if (cur.consume(',')) continue;
        auto key = cur.read_string();
        if (!key || !cur.consume(':')) break;

        char c = cur.peek();
        if (*key == "req_id" && c == '"') {
            cmd.req_id = cur.read_string().value_or("");
        } else if (*key == "op" && c == '"') {
            cmd.op = cur.read_string().value_or("");
        } else if (*key == "section_type" && c == '"') {
            cmd.section_type = cur.read_string().value_or("");
        } else if (*key == "name") {
            if (c == '"') {
                cmd.name = cur.read_string();
            } else {
                cur.skip_value();
            }
        } else if (*key == "section_id" && c == '"') {
            cmd.section_id = cur.read_string().value_or("");
        } else if (*key == "actor" && c == '"') {
            cmd.actor = cur.read_string().value_or("");
        } else if (*key == "options" && c == '{') {
            cmd.has_explicit_options = true;
            cmd.options = cur.read_string_map();
        } else if (*key == "lists") {
            if (c == '{') {
                cmd.lists = cur.read_lists_map();
            } else {
                cur.skip_value();
            }
        } else if (c == '"') {
            // Preserve legacy flat {"key":"val"} payloads
            if (auto val = cur.read_string()) {
                if (!cmd.has_explicit_options) cmd.options[*key] = *val;
            }
        } else if (c == '{' || c == '[') {
            cur.skip_value();
        } else {
            std::string raw = cur.read_scalar_raw();
            if (!cmd.has_explicit_options && !raw.empty() && raw != "null") {
                cmd.options[*key] = raw;
            }
        }
    }
    return cmd;
}

struct AppContext {
    uci::Manager manager;
    std::mutex mu;
    std::map<std::string, fs::file_time_type> mtimes;
    std::map<std::string, uint64_t> versions;
};

uint64_t next_version(AppContext& ctx, const std::string& pkg_name) {
    return ++ctx.versions[pkg_name];
}

void publish_package(mosquitto* mosq, AppContext& ctx, const uci::Package& pkg) {
    uint64_t ver = next_version(ctx, pkg.name);
    std::string topic = "aircraft/uci/state/" + pkg.name;
    std::string json = uci::package_to_json(pkg, ver);
    mosquitto_publish(mosq, nullptr, topic.c_str(),
                      static_cast<int>(json.size()), json.data(), 1, true);
}

void publish_all_packages(mosquitto* mosq, AppContext& ctx) {
    std::lock_guard lock(ctx.mu);
    for (const auto& name : ctx.manager.list_packages()) {
        if (auto pkg = ctx.manager.load_package(name)) {
            publish_package(mosq, ctx, *pkg);
            std::error_code ec;
            auto t = fs::last_write_time(ctx.manager.config_dir() / name, ec);
            if (!ec) ctx.mtimes[name] = t;
        }
    }
}

void on_connect(mosquitto* mosq, void* userdata, int rc) {
    auto* ctx = static_cast<AppContext*>(userdata);
    if (rc == 0) {
        std::cout << "[mqtt-uci-cpp] Connected to MQTT broker" << std::endl;
        mosquitto_subscribe(mosq, nullptr, "aircraft/uci/cmd/#", 1);
        const char* online = "{\"service\":\"mqtt-uci-cpp\",\"status\":\"online\"}";
        mosquitto_publish(mosq, nullptr, "aircraft/system/health/mqtt-uci-cpp",
                          static_cast<int>(std::strlen(online)), online, 1, true);
        publish_all_packages(mosq, *ctx);
    } else {
        std::cerr << "[mqtt-uci-cpp] Connect failed rc=" << rc << std::endl;
    }
}

void publish_ack(mosquitto* mosq, const std::string& req_id, const std::string& pkg,
                 bool ok, uint64_t version, const std::string& error = "") {
    if (req_id.empty()) return;
    std::string topic = "aircraft/uci/ack/" + req_id;
    std::string json = "{\"req_id\":\"" + uci::json_escape(req_id) +
                       "\",\"pkg\":\"" + uci::json_escape(pkg) +
                       "\",\"ok\":" + (ok ? "true" : "false") +
                       ",\"version\":" + std::to_string(version) +
                       (error.empty() ? "" : ",\"error\":\"" + uci::json_escape(error) + "\"") +
                       "}";
    mosquitto_publish(mosq, nullptr, topic.c_str(),
                      static_cast<int>(json.size()), json.data(), 1, false);
}

void on_message(mosquitto* mosq, void* userdata, const mosquitto_message* msg) {
    if (!msg || !msg->topic) return;
    auto* ctx = static_cast<AppContext*>(userdata);
    std::string topic(msg->topic);
    std::string payload(static_cast<const char*>(msg->payload),
                        static_cast<size_t>(msg->payloadlen));

    const std::string prefix = "aircraft/uci/cmd/";
    if (!topic.starts_with(prefix)) return;

    std::string rest = topic.substr(prefix.size());
    size_t slash = rest.find('/');
    if (slash == std::string::npos) return;

    std::string pkg_name = rest.substr(0, slash);
    std::string section_id = rest.substr(slash + 1);

    UciCommand cmd = parse_uci_command(payload);
    std::string op = cmd.op;
    if (op.empty()) {
        if (section_id == "_delete") op = "delete";
        else if (section_id == "_create") op = "create";
        else op = "set";
    }

    std::lock_guard lock(ctx->mu);
    bool changed = false;
    std::string err;

    if (op == "delete") {
        std::string target = !cmd.section_id.empty() ? cmd.section_id
                             : (cmd.options.contains("section_id") ? cmd.options.at("section_id")
                                : (section_id != "_delete" ? section_id : ""));
        if (!target.empty()) {
            changed = ctx->manager.delete_section(pkg_name, target);
            if (!changed) err = "section not found or delete failed";
        } else {
            err = "missing section_id";
        }
    } else if (op == "create") {
        if (!cmd.section_type.empty()) {
            changed = ctx->manager.create_section(
                pkg_name,
                cmd.section_type,
                cmd.name,
                cmd.options,
                cmd.lists.value_or(std::map<std::string, std::vector<std::string>>{}));
            if (!changed) err = "create section failed";
        } else {
            err = "missing section_type";
        }
    } else if (op == "set") {
        if (!cmd.options.empty() || cmd.lists.has_value()) {
            changed = ctx->manager.update_section(pkg_name, section_id, cmd.options, cmd.lists);
            if (!changed) err = "section not found or write failed";
        } else {
            err = "no valid options in payload";
        }
    } else {
        err = "unsupported op: " + op;
    }

    if (changed) {
        if (auto updated = ctx->manager.load_package(pkg_name)) {
            publish_package(mosq, *ctx, *updated);
            uint64_t ver = ctx->versions[pkg_name];
            std::error_code ec;
            ctx->mtimes[pkg_name] = fs::last_write_time(ctx->manager.config_dir() / pkg_name, ec);
            std::cout << "[mqtt-uci-cpp] " << op << " & published UCI package: " << pkg_name
                      << " v" << ver
                      << (cmd.actor.empty() ? "" : " actor=" + cmd.actor)
                      << (cmd.req_id.empty() ? "" : " req_id=" + cmd.req_id) << std::endl;
            publish_ack(mosq, cmd.req_id, pkg_name, true, ver);
        } else {
            uint64_t ver = ctx->versions[pkg_name];
            publish_ack(mosq, cmd.req_id, pkg_name, false, ver, "failed to reload updated package");
        }
    } else {
        uint64_t ver = ctx->versions[pkg_name];
        publish_ack(mosq, cmd.req_id, pkg_name, false, ver, err);
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string host = "127.0.0.1";
    int port = 1883;
    std::string uci_dir = "./data/uci";
    std::string backup_dir = "./data/uci_backup";
    bool openwrt_mode = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--host" && i + 1 < argc) host = argv[++i];
        else if (arg == "--port" && i + 1 < argc) port = std::stoi(argv[++i]);
        else if (arg == "--uci-dir" && i + 1 < argc) uci_dir = argv[++i];
        else if (arg == "--backup-dir" && i + 1 < argc) backup_dir = argv[++i];
        else if (arg == "--openwrt") openwrt_mode = true;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    mosquitto_lib_init();

    AppContext ctx{uci::Manager(uci_dir, backup_dir, openwrt_mode), {}, {}, {}};
    mosquitto* mosq = mosquitto_new("aircraft-mqtt-uci-cpp", true, &ctx);
    if (!mosq) {
        std::cerr << "[mqtt-uci-cpp] Failed to allocate mosquitto client" << std::endl;
        return 1;
    }

    const char* offline = "{\"service\":\"mqtt-uci-cpp\",\"status\":\"offline\"}";
    mosquitto_will_set(mosq, "aircraft/system/health/mqtt-uci-cpp",
                       static_cast<int>(std::strlen(offline)), offline, 1, true);
    mosquitto_connect_callback_set(mosq, on_connect);
    mosquitto_message_callback_set(mosq, on_message);

    std::cout << "[mqtt-uci-cpp] Starting C++23 UCI-MQTT daemon (broker="
              << host << ":" << port << ", uci_dir=" << uci_dir
              << ", openwrt=" << (openwrt_mode ? "true" : "false") << ")" << std::endl;

    mosquitto_connect_async(mosq, host.c_str(), port, 30);
    mosquitto_loop_start(mosq);

    // Watch UCI directory for external edits (e.g., LuCI or CLI `uci commit`)
    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        std::lock_guard lock(ctx.mu);
        for (const auto& name : ctx.manager.list_packages()) {
            std::error_code ec;
            auto mtime = fs::last_write_time(ctx.manager.config_dir() / name, ec);
            if (ec) continue;
            auto it = ctx.mtimes.find(name);
            if (it == ctx.mtimes.end() || it->second != mtime) {
                ctx.mtimes[name] = mtime;
                if (auto pkg = ctx.manager.load_package(name)) {
                    publish_package(mosq, ctx, *pkg);
                    std::cout << "[mqtt-uci-cpp] Detected file change, republished: "
                              << name << " v" << ctx.versions[name] << std::endl;
                }
            }
        }
    }

    mosquitto_disconnect(mosq);
    mosquitto_loop_stop(mosq, true);
    mosquitto_destroy(mosq);
    mosquitto_lib_cleanup();
    return 0;
}
