#include "settings.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <regex>
#include <utility>

static std::string TrimSetting(const std::string& text) {
  auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) {
    return {};
  }
  return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

Settings Settings::Load() {
  nlohmann::json settings = {{"host", "127.0.0.1"},
                             {"http_port", "8090"},
                             {"db_path", "ashare.db"},
                             {"bark_server_url", ""},
                             {"log_level", "debug"},
                             {"log_file", "gridweaver-ashare.log"},
                             {"default_password", ""}};

  if (std::filesystem::exists("server.properties")) {
    std::ifstream file("server.properties");
    if (!file) {
      throw std::runtime_error("Cannot read server.properties");
    }
    std::string line;
    size_t line_number = 0;
    while (std::getline(file, line)) {
      ++line_number;
      line = TrimSetting(line);
      if (line.empty() || line.front() == '#') {
        continue;
      }
      auto separator = line.find('=');
      auto key = TrimSetting(line.substr(0, separator));
      if (separator == std::string::npos || !settings.contains(key)) {
        throw std::runtime_error(
            "Invalid setting in server.properties at line " +
            std::to_string(line_number));
      }
      settings[key] = TrimSetting(line.substr(separator + 1));
    }
    if (file.bad()) {
      throw std::runtime_error("Cannot read server.properties");
    }
  } else if (std::filesystem::exists("ashare.json")) {
    throw std::runtime_error(
        "Migrate ashare.json to server.properties before starting");
  }

  for (const auto& [key, env] :
       {std::pair{"host", "ASHARE_HOST"},
        {"db_path", "ASHARE_DB"},
        {"http_port", "ASHARE_PORT"},
        {"default_password", "ASHARE_ADMIN_PASSWORD"}}) {
    if (const char* value = std::getenv(env); value && *value) {
      settings[key] = value;
    }
  }

  auto text = settings.at("http_port").get<std::string>();
  if (text.empty() || text.size() > 5 ||
      text.find_first_not_of("0123456789") != std::string::npos) {
    throw std::runtime_error("Invalid http_port");
  }
  settings["http_port"] = std::stoi(text);
  if (settings.at("http_port") < 1 || settings.at("http_port") > 65535 ||
      settings.at("host") == "" || settings.at("db_path") == "") {
    throw std::runtime_error("Invalid host, port, or database setting");
  }
  auto bark = settings.at("bark_server_url").get<std::string>();
  if (!bark.empty() && bark.back() == '/') bark.pop_back();
  if (!bark.empty() && !std::regex_match(bark, std::regex(R"(https?://[A-Za-z0-9.-]+(:[0-9]{1,5})?)"))) {
    throw std::runtime_error("Invalid bark_server_url: expected an HTTP(S) origin");
  }
  return {settings.at("host"),     settings.at("http_port"),
          settings.at("db_path"),  settings.at("log_level"),
          settings.at("log_file"), settings.at("default_password"), bark};
}
