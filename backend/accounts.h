#pragma once

#include <nlohmann/json.hpp>

#include "db.h"

class Accounts {
 public:
  using Json = nlohmann::json;

  Accounts(Database& database, const std::string& bark_server);

  Json CurrentUser(const std::string& token, bool admin = false);

  void AddUser(const std::string& name, const std::string& password,
               bool admin);

  void EnsureAdmin(const std::string& password);

  std::string Login(const Json& input);

  void Logout(const std::string& token);

  void SetBark(int uid, const std::string& key);

  void ConfirmBark(const std::string& key) const;

  Json List();

  void ChangePassword(const std::string& id, const std::string& password);

  void Remove(const std::string& id, int current_user);

 private:
  Database& db;
  std::string bark_server_;
};
