#pragma once

#include <string>

struct Settings {
  static Settings Load();

  std::string host;
  int port;
  std::string database_path;
  std::string log_level;
  std::string log_file;
  std::string default_password;
  std::string bark_server_url;
};
