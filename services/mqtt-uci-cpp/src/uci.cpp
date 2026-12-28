#include "uci.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>

namespace uci {

namespace fs = std::filesystem;

void Section::set_option(const std::string& key, const std::string& value) {
    if (key == "uuid") return;
    for (auto& [k, v] : options) {
        if (k == key) {
            v = value;
            return;
        }
    }
    options.emplace_back(key, value);
}

std::optional<std::string> Section::get_option(const std::string& key) const {
    for (const auto& [k, v] : options) {
        if (k == key) return v;
    }
    return std::nullopt;
}

std::string generate_uuid_v4() {
    static thread_local std::mt19937_64 rng(std::random_device{}());
    std::uniform_int_distribution<uint32_t> dist(0, 255);
    std::array<uint8_t, 16> bytes{};
    for (auto& b : bytes) b = static_cast<uint8_t>(dist(rng));
    bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0F) | 0x40);
    bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3F) | 0x80);

    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) oss << '-';
        oss << std::setw(2) << static_cast<int>(bytes[i]);
    }
    return oss.str();
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

namespace {

std::vector<std::string> tokenize_line(const std::string& line) {
    std::vector<std::string> tokens;
    std::string cur;
    bool in_single = false;
    bool in_double = false;
    bool escaped = false;
    bool has_token = false;

    for (char ch : line) {
        if (escaped) {
            cur.push_back(ch);
            escaped = false;
            has_token = true;
            continue;
        }
        if (ch == '\\' && !in_single) {
            escaped = true;
            has_token = true;
            continue;
        }
        if (ch == '\'' && !in_double) {
            in_single = !in_single;
            has_token = true;
            continue;
        }
        if (ch == '"' && !in_single) {
            in_double = !in_double;
            has_token = true;
            continue;
        }
        if (ch == '#' && !in_single && !in_double) {
            break;
        }
        if (std::isspace(static_cast<unsigned char>(ch)) && !in_single && !in_double) {
            if (has_token) {
                tokens.push_back(std::move(cur));
                cur.clear();
                has_token = false;
            }
        } else {
            cur.push_back(ch);
            has_token = true;
        }
    }
    if (has_token) tokens.push_back(std::move(cur));
    return tokens;
}

std::string quote_uci(const std::string& val) {
    std::string out = "'";
    for (char c : val) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('\'');
    return out;
}

std::string join_from(const std::vector<std::string>& toks, size_t start) {
    std::string out;
    for (size_t i = start; i < toks.size(); ++i) {
        if (i > start) out.push_back(' ');
        out += toks[i];
    }
    return out;
}

}  // namespace

Package parse_uci(const std::string& package_name, const std::string& content) {
    Package pkg;
    pkg.name = package_name;

    std::istringstream iss(content);
    std::string line;
    std::optional<Section> current;

    while (std::getline(iss, line)) {
        auto tokens = tokenize_line(line);
        if (tokens.empty()) continue;

        if (tokens[0] == "config" && tokens.size() >= 2) {
            if (current.has_value()) {
                pkg.sections.push_back(std::move(*current));
            }
            Section sec;
            sec.section_type = tokens[1];
            if (tokens.size() >= 3) sec.name = tokens[2];
            current = std::move(sec);
        } else if (tokens[0] == "option" && tokens.size() >= 3 && current.has_value()) {
            const std::string& key = tokens[1];
            std::string val = join_from(tokens, 2);
            if (key == "uuid") {
                current->uuid = std::move(val);
            } else {
                current->set_option(key, val);
            }
        } else if (tokens[0] == "list" && tokens.size() >= 3 && current.has_value()) {
            const std::string& key = tokens[1];
            current->lists[key].push_back(join_from(tokens, 2));
        }
    }

    if (current.has_value()) {
        pkg.sections.push_back(std::move(*current));
    }
    std::map<std::string, size_t> type_counts;
    for (auto& sec : pkg.sections) {
        size_t idx = type_counts[sec.section_type]++;
        if (sec.uuid.empty()) {
            if (sec.name.has_value() && !sec.name->empty()) {
                sec.uuid = package_name + ":" + sec.section_type + ":" + *sec.name;
            } else {
                sec.uuid = package_name + ":" + sec.section_type + ":@" + std::to_string(idx);
            }
        }
    }
    return pkg;
}

static bool is_system_package(const std::string& package_name) {
    return package_name == "system" || package_name == "network" ||
           package_name == "wireless" || package_name == "firewall" ||
           package_name == "dhcp";
}

std::string serialize_uci(const Package& pkg) {
    const bool emit_uuid = !is_system_package(pkg.name);
    std::ostringstream out;
    for (size_t i = 0; i < pkg.sections.size(); ++i) {
        const auto& sec = pkg.sections[i];
        if (i > 0) out << '\n';
        if (sec.name && !sec.name->empty()) {
            out << "config " << sec.section_type << ' ' << quote_uci(*sec.name) << '\n';
        } else {
            out << "config " << sec.section_type << '\n';
        }
        if (emit_uuid && !sec.uuid.empty()) {
            out << "\toption uuid " << quote_uci(sec.uuid) << '\n';
        }
        for (const auto& [k, v] : sec.options) {
            out << "\toption " << k << ' ' << quote_uci(v) << '\n';
        }
        for (const auto& [k, vals] : sec.lists) {
            for (const auto& v : vals) {
                out << "\tlist " << k << ' ' << quote_uci(v) << '\n';
            }
        }
    }
    return out.str();
}

std::string package_to_json(const Package& pkg, uint64_t version) {
    std::ostringstream out;
    out << "{\"name\":\"" << json_escape(pkg.name) << "\",\"version\":" << version
        << ",\"sections\":[";
    for (size_t i = 0; i < pkg.sections.size(); ++i) {
        const auto& s = pkg.sections[i];
        if (i > 0) out << ',';
        out << "{\"section_type\":\"" << json_escape(s.section_type) << "\",\"name\":";
        if (s.name.has_value()) {
            out << '"' << json_escape(*s.name) << '"';
        } else {
            out << "null";
        }
        out << ",\"uuid\":\"" << json_escape(s.uuid) << "\",\"options\":{";
        for (size_t j = 0; j < s.options.size(); ++j) {
            if (j > 0) out << ',';
            out << '"' << json_escape(s.options[j].first) << "\":\""
                << json_escape(s.options[j].second) << '"';
        }
        out << "},\"lists\":{";
        size_t l_idx = 0;
        for (const auto& [k, vals] : s.lists) {
            if (l_idx++ > 0) out << ',';
            out << '"' << json_escape(k) << "\":[";
            for (size_t v_idx = 0; v_idx < vals.size(); ++v_idx) {
                if (v_idx > 0) out << ',';
                out << '"' << json_escape(vals[v_idx]) << '"';
            }
            out << ']';
        }
        out << "}}";
    }
    out << "]}";
    return out.str();
}

Manager::Manager(fs::path config_dir, fs::path backup_dir, bool openwrt_mode)
    : config_dir_(std::move(config_dir)),
      backup_dir_(std::move(backup_dir)),
      openwrt_mode_(openwrt_mode) {}

bool Manager::is_valid_package_name(const std::string& name) {
    if (name.empty()) return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-';
    });
}

std::vector<std::string> Manager::list_packages() const {
    std::vector<std::string> names;
    if (!fs::exists(config_dir_)) return names;
    for (const auto& entry : fs::directory_iterator(config_dir_)) {
        if (!entry.is_regular_file()) continue;
        auto name = entry.path().filename().string();
        if (!name.empty() && name[0] != '.' && is_valid_package_name(name)) {
            names.push_back(std::move(name));
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::optional<Package> Manager::load_package(const std::string& name) const {
    if (!is_valid_package_name(name)) return std::nullopt;
    auto path = config_dir_ / name;
    std::ifstream ifs(path);
    if (!ifs) return std::nullopt;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return parse_uci(name, ss.str());
}

bool Manager::save_package(const Package& pkg) const {
    if (!is_valid_package_name(pkg.name)) return false;
    std::error_code ec;
    fs::create_directories(config_dir_, ec);

    auto path = config_dir_ / pkg.name;
    if (fs::exists(path)) {
        fs::create_directories(backup_dir_, ec);
        auto now = std::chrono::system_clock::now().time_since_epoch();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        auto bak = backup_dir_ / (pkg.name + "." + std::to_string(ms) + ".bak");
        fs::copy_file(path, bak, fs::copy_options::overwrite_existing, ec);
    }

    auto tmp = config_dir_ / ("." + pkg.name + ".tmp");
    {
        std::ofstream ofs(tmp, std::ios::trunc);
        if (!ofs) return false;
        ofs << serialize_uci(pkg);
    }
    fs::rename(tmp, path, ec);
    if (ec) return false;

    if (openwrt_mode_) {
        trigger_openwrt_reload(pkg.name);
    }
    return true;
}

bool Manager::create_section(const std::string& package_name,
                             const std::string& section_type,
                             const std::optional<std::string>& name,
                             const std::map<std::string, std::string>& options,
                             const std::map<std::string, std::vector<std::string>>& lists) const {
    if (!is_valid_package_name(package_name) || section_type.empty()) return false;
    auto pkg = load_package(package_name).value_or(Package{package_name, {}});

    Section sec;
    sec.section_type = section_type;
    if (name.has_value() && !name->empty()) sec.name = *name;
    sec.uuid = generate_uuid_v4();
    for (const auto& [k, v] : options) {
        sec.set_option(k, v);
    }
    sec.lists = lists;
    pkg.sections.push_back(std::move(sec));
    return save_package(pkg);
}

bool Manager::update_section(const std::string& package_name,
                             const std::string& section_id,
                             const std::map<std::string, std::string>& options,
                             const std::optional<std::map<std::string, std::vector<std::string>>>& lists) const {
    auto pkg = load_package(package_name);
    if (!pkg) return false;

    for (auto& sec : pkg->sections) {
        if (sec.uuid == section_id || (sec.name && *sec.name == section_id)) {
            for (const auto& [k, v] : options) {
                sec.set_option(k, v);
            }
            if (lists.has_value()) {
                for (const auto& [k, v] : *lists) {
                    sec.lists[k] = v;
                }
            }
            return save_package(*pkg);
        }
    }
    return false;
}

bool Manager::delete_section(const std::string& package_name,
                             const std::string& section_id) const {
    auto pkg = load_package(package_name);
    if (!pkg) return false;
    auto orig = pkg->sections.size();
    std::erase_if(pkg->sections, [&](const Section& s) {
        return s.uuid == section_id || (s.name && *s.name == section_id);
    });
    if (pkg->sections.size() == orig) return false;
    return save_package(*pkg);
}

void Manager::trigger_openwrt_reload(const std::string& package_name) const {
    if (package_name == "system" || package_name == "network" ||
        package_name == "wireless" || package_name == "firewall" ||
        package_name == "dhcp") {
        std::cout << "[uci-cpp] Triggering OpenWrt reload_config for " << package_name << std::endl;
        const pid_t pid = fork();
        if (pid < 0) {
            std::cerr << "[uci-cpp] fork failed for reload_config (" << package_name << ")" << std::endl;
            return;
        }
        if (pid == 0) {
            char prog[] = "reload_config";
            char* const argv[] = {prog, nullptr};
            execvp(prog, argv);
            _exit(127);
        }
        int status = 0;
        if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            const int rc = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            std::cerr << "[uci-cpp] reload_config failed (rc=" << rc << ") for " << package_name << std::endl;
        }
    }
}

}  // namespace uci
