#include <drogon/drogon.h>

#include <cstdlib>
#include <filesystem>

int main(int argc, char* argv[]) {
  const char* cfg_env = std::getenv("DROGON_CONFIG");
  std::string cfg_path = (argc > 1) ? argv[1] : (cfg_env ? cfg_env : "config.json");

  if (!std::filesystem::exists(cfg_path)) {
    LOG_ERROR << "Config file not found: " << cfg_path;
    return 1;
  }

  LOG_INFO << "Loading Drogon config from " << cfg_path;
  drogon::app().loadConfigFile(cfg_path).run();
  return 0;
}
