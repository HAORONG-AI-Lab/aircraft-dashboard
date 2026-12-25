#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace uci {

struct Section {
    std::string section_type;
    std::optional<std::string> name;
    std::string uuid;
    std::vector<std::pair<std::string, std::string>> options;
    std::map<std::string, std::vector<std::string>> lists;

    void set_option(const std::string& key, const std::string& value);
    std::optional<std::string> get_option(const std::string& key) const;
};

struct Package {
    std::string name;
    std::vector<Section> sections;
};

std::string generate_uuid_v4();
std::string json_escape(const std::string& s);

Package parse_uci(const std::string& package_name, const std::string& content);
std::string serialize_uci(const Package& pkg);
std::string package_to_json(const Package& pkg, uint64_t version = 0);

class Manager {
public:
    Manager(std::filesystem::path config_dir,
            std::filesystem::path backup_dir,
            bool openwrt_mode);

    std::vector<std::string> list_packages() const;
    std::optional<Package> load_package(const std::string& name) const;
    bool save_package(const Package& pkg) const;
    bool create_section(const std::string& package_name,
                        const std::string& section_type,
                        const std::optional<std::string>& name,
                        const std::map<std::string, std::string>& options,
                        const std::map<std::string, std::vector<std::string>>& lists = {}) const;
    bool update_section(const std::string& package_name,
                        const std::string& section_id,
                        const std::map<std::string, std::string>& options,
                        const std::optional<std::map<std::string, std::vector<std::string>>>& lists = std::nullopt) const;
    bool delete_section(const std::string& package_name,
                        const std::string& section_id) const;

    const std::filesystem::path& config_dir() const { return config_dir_; }

private:
    static bool is_valid_package_name(const std::string& name);
    void trigger_openwrt_reload(const std::string& package_name) const;

    std::filesystem::path config_dir_;
    std::filesystem::path backup_dir_;
    bool openwrt_mode_;
};

}  // namespace uci
