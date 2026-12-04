#pragma once

#include <regex>
#include <nlohmann/json.hpp>

#include "auth.hpp"
#include "db.hpp"
#include "request_error.hpp"

class Accounts {
 public:
  using Json = nlohmann::json;

  explicit Accounts(Database& database) : db(database) {}

  Json CurrentUser(const std::string& token, bool admin = false) {
    Query row(db,
              "SELECT id,name,admin,bark<>'' FROM users JOIN sessions ON uid=id "
              "WHERE token=? AND expires>unixepoch()");
    row.Bind(1, token);
    if (!row.Next()) {
      throw HttpError(401, "Sign in first.");
    }
    if (admin && !row.Number(2)) {
      throw HttpError(403, "Administrator access required.");
    }
    return {{"id", row.Number(0)},
            {"username", row.Text(1)},
            {"admin", bool(row.Number(2))},
            {"bark_enabled", bool(row.Number(3))}};
  }

  void AddUser(const std::string& name, const std::string& password, bool admin) {
    if (name.empty() || name.size() > 80) {
      throw HttpError(400, "Invalid username length.");
    }

    Query duplicate(db, "SELECT 1 FROM users WHERE name=?");
    duplicate.Bind(1, name);
    if (duplicate.Next()) {
      throw HttpError(409, "Username already exists.");
    }

    Query(db, "INSERT INTO users(name,hash,admin) VALUES(?,?,?)")
        .Bind(1, name)
        .Bind(2, HashPassword(password, RandomToken()))
        .Bind(3, admin)
        .Next();
  }

  void EnsureAdmin(const std::string& password) {
    Query count(db, "SELECT count(*) FROM users");
    count.Next();
    if (!count.Number(0)) {
      if (password.empty()) {
        throw std::runtime_error(
            "Set default_password in server.properties before first launch");
      }
      AddUser("admin", password, true);
    }
  }

  std::string Login(const Json& input) {
    Query row(db, "SELECT id,hash FROM users WHERE name=?");
    row.Bind(1, input.at("username").get<std::string>());
    if (!row.Next() ||
        !PasswordMatches(input.at("password"), row.Text(1))) {
      throw HttpError(401, "Invalid username or password.");
    }

    auto sid = RandomToken();
    Query(db, "DELETE FROM sessions WHERE expires<=unixepoch()").Next();
    Query(db, "INSERT INTO sessions VALUES(?,?,unixepoch()+604800)")
        .Bind(1, sid)
        .Bind(2, row.Number(0))
        .Next();
    return sid;
  }

  void Logout(const std::string& token) {
    Query(db, "DELETE FROM sessions WHERE token=?")
        .Bind(1, token)
        .Next();
  }

  void SetBark(int uid, const std::string& key) {
    if (!std::regex_match(key, std::regex("[A-Za-z0-9_-]{0,128}"))) {
      throw HttpError(400, "Enter a valid Bark device key.");
    }
    Transaction tx(db);
    Query(db, "UPDATE users SET bark=? WHERE id=?")
        .Bind(1, key)
        .Bind(2, uid)
        .Next();
    if (key.empty()) {
      Query(db, "DELETE FROM outbox WHERE uid=?")
          .Bind(1, uid)
          .Next();
    }
    tx.Commit();
  }

  Json List() {
    Json list = Json::array();
    Query row(db, "SELECT id,name,admin FROM users ORDER BY id");
    while (row.Next()) {
      list.push_back({{"id", row.Number(0)},
                      {"username", row.Text(1)},
                      {"admin", bool(row.Number(2))}});
    }
    return list;
  }

  void ChangePassword(const std::string& id, const std::string& password) {
    Transaction tx(db);
    Query(db, "UPDATE users SET hash=? WHERE id=?")
        .Bind(1, HashPassword(password, RandomToken()))
        .Bind(2, id)
        .Next();
    if (!sqlite3_changes(db.handle())) {
      throw HttpError(404, "User not found.");
    }
    Query(db, "DELETE FROM sessions WHERE uid=?").Bind(1, id).Next();
    tx.Commit();
  }

  void Remove(const std::string& id, int current_user) {
    Query(db, "DELETE FROM users WHERE id=? AND id<>?")
        .Bind(1, id)
        .Bind(2, current_user)
        .Next();
    if (!sqlite3_changes(db.handle())) {
      throw HttpError(400, "User does not exist or is the current user.");
    }
  }

 private:
  Database& db;
};
