#include <httplib.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <regex>
#include <thread>
#include <utility>

#include "auth.hpp"
#include "market.hpp"
#include "service.hpp"
#include "wire_crypto.h"

using Request = httplib::Request;
using Response = httplib::Response;
struct HttpError : std::runtime_error {
  int status;
  HttpError(int s, const char* message)
      : std::runtime_error(message), status(s) {}
};
static std::string SessionToken(const Request& req) {
  static const std::regex cookie("(?:^|; *)ash_session=([0-9a-f]{64})(?:;|$)");
  auto cookies = req.get_header_value("Cookie");
  std::smatch match;
  return std::regex_search(cookies, match, cookie) ? match[1].str() : "";
}
static Json CurrentUser(Database& db, const Request& req, bool admin = false) {
  Query row(db,
            "SELECT id,name,admin,bark<>'' FROM users JOIN sessions ON uid=id "
            "WHERE token=? AND expires>unixepoch()");
  row.Bind(1, SessionToken(req));
  if (!row.Next()) throw HttpError(401, "Sign in first.");
  if (admin && !row.Number(2))
    throw HttpError(403, "Administrator access required.");
  return {{"id", row.Number(0)},
          {"username", row.Text(1)},
          {"admin", bool(row.Number(2))},
          {"bark_enabled", bool(row.Number(3))}};
}
static Json ReadInput(const Request& req) {
  auto body = Json::parse(req.body);
  if (!body.is_object()) throw HttpError(400, "Expected a JSON object.");
  return body;
}
static void AddUser(Database& db, const std::string& name,
                    const std::string& password, bool admin) {
  if (name.empty() || name.size() > 80)
    throw HttpError(400, "Invalid username length.");
  Query dup(db, "SELECT 1 FROM users WHERE name=?");
  dup.Bind(1, name);
  if (dup.Next()) throw HttpError(409, "Username already exists.");
  Query(db, "INSERT INTO users(name,hash,admin) VALUES(?,?,?)")
      .Bind(1, name)
      .Bind(2, HashPassword(password, RandomToken()))
      .Bind(3, admin)
      .Next();
}
static std::string TrimSetting(const std::string& text) {
  auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

static Json LoadSettings() {
  Json settings = {{"host", "127.0.0.1"}, {"http_port", "8090"},
                   {"db_path", "ashare.sqlite3"}, {"web_root", "web/dist"},
                   {"default_password", ""}};
  if (std::filesystem::exists("server.properties")) {
    std::ifstream file("server.properties");
    if (!file) throw std::runtime_error("Cannot read server.properties");
    std::string line;
    size_t line_number = 0;
    while (std::getline(file, line)) {
      ++line_number;
      line = TrimSetting(line);
      if (line.empty() || line.front() == '#') continue;
      auto separator = line.find('=');
      auto key = TrimSetting(line.substr(0, separator));
      if (separator == std::string::npos || !settings.contains(key))
        throw std::runtime_error("Invalid setting in server.properties at line " +
                                 std::to_string(line_number));
      settings[key] = TrimSetting(line.substr(separator + 1));
    }
    if (file.bad()) throw std::runtime_error("Cannot read server.properties");
  } else if (std::filesystem::exists("ashare.json")) {
    throw std::runtime_error("Migrate ashare.json to server.properties before starting");
  }
  for (const auto& [key, env] : {std::pair{"host", "ASHARE_HOST"},
                                 {"db_path", "ASHARE_DB"}, {"web_root", "ASHARE_WEB"},
                                 {"http_port", "ASHARE_PORT"},
                                 {"default_password", "ASHARE_ADMIN_PASSWORD"}}) {
    if (const char* value = std::getenv(env); value && *value) settings[key] = value;
  }
  auto text = settings.at("http_port").get<std::string>();
  if (text.empty() || text.size() > 5 || text.find_first_not_of("0123456789") != std::string::npos)
    throw std::runtime_error("Invalid http_port");
  settings["http_port"] = std::stoi(text);
  if (settings.at("http_port") < 1 || settings.at("http_port") > 65535 ||
      settings.at("host") == "" || settings.at("db_path") == "")
    throw std::runtime_error("Invalid host, port, or database setting");
  return settings;
}

static void RegisterRoutes(httplib::Server& http, Service& svc) {
  auto& db = svc.db;
  static const wire::KeyPair server_key;
  http.set_payload_max_length(131072);
  http.set_pre_routing_handler([](const Request& req, Response& res) {
    if (req.path.rfind("/api/", 0) == 0)
      res.set_header("Cache-Control", "no-store");
    res.set_header("X-Content-Type-Options", "nosniff");
    if (req.get_header_value("Sec-Fetch-Site") == "cross-site") {
      res.status = 403;
      res.set_content(R"({"error":"Invalid request origin or content type."})",
                      "application/json");
      return httplib::Server::HandlerResponse::Handled;
    }
    return httplib::Server::HandlerResponse::Unhandled;
  });
  http.Get("/api/wire/key", [](const Request&, Response& res) {
    res.set_content(Json{{"publicKey", server_key.publicKey()}}.dump(),
                    "application/json");
  });
  auto api = [&svc](auto handler) {
    return [&svc, handler](const Request& encrypted, Response& res) {
      Json result;
      std::optional<wire::Keys> keys;
      const auto binding = encrypted.method + "\n" + encrypted.path;
      try {
        keys.emplace(server_key.server(encrypted.get_header_value("X-Wire-Key")));
        const bool header = encrypted.method == "GET" || encrypted.method == "DELETE";
        if (encrypted.target != encrypted.path || encrypted.has_header("Authorization") ||
            encrypted.get_header_value_count("X-Wire-Key") != 1 ||
            encrypted.get_header_value_count("X-Wire-Data") != (header ? 1u : 0u) ||
            (header ? !encrypted.body.empty() : encrypted.get_header_value("Content-Type") != "text/plain"))
          throw HttpError(400, "Invalid encrypted request.");
        auto packet = Json::parse(wire::open(keys->rx,
            header ? encrypted.get_header_value("X-Wire-Data") : encrypted.body,
            "gw1/request\n" + binding));
        if (packet.at("query") != "" || packet.at("token") != "")
          throw HttpError(400, "Unsupported request fields.");
        Request req = encrypted;
        req.body = packet.at("body").get<std::string>();
        if (req.body.size() > 65536 || (header && !req.body.empty()))
          throw HttpError(400, "Invalid request body.");
        std::lock_guard lock(svc.mutex);
        result = handler(req, res);
      } catch (const HttpError& e) {
        res.status = e.status;
        result = {{"error", e.what()}};
      } catch (const std::invalid_argument& e) {
        res.status = 400;
        result = {{"error", e.what()}};
      } catch (const Json::exception&) {
        res.status = 400;
        result = {{"error", "Missing field or invalid field type."}};
      } catch (const std::exception& e) {
        std::cerr << "API: " << e.what() << '\n';
        res.status = 500;
        result = {{"error", "Server error."}};
      }
      if (!keys) {
        res.status = 400;
        res.set_content("Invalid encrypted request.", "text/plain");
        return;
      }
      if (res.status < 0) res.status = 200;
      res.set_content(wire::seal(keys->tx, result.dump(), "gw1/response\n" +
          binding + "\n" + std::to_string(res.status)), "text/plain");
    };
  };
  http.Post(
      "/api/login", api([&db](const Request& req, Response& res) {
        auto b = ReadInput(req);
        Query row(db, "SELECT id,hash FROM users WHERE name=?");
        row.Bind(1, b.at("username").get<std::string>());
        if (!row.Next() || !PasswordMatches(b.at("password"), row.Text(1)))
          throw HttpError(401, "Invalid username or password.");
        auto sid = RandomToken();
        Query(db, "DELETE FROM sessions WHERE expires<=unixepoch()").Next();
        Query(db, "INSERT INTO sessions VALUES(?,?,unixepoch()+604800)")
            .Bind(1, sid)
            .Bind(2, row.Number(0))
            .Next();
        res.set_header(
            "Set-Cookie",
            "ash_session=" + sid +
                "; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=604800");
        return Json::object();
      }));
  http.Post("/api/logout", api([&db](const Request& req, Response& res) {
              Query(db, "DELETE FROM sessions WHERE token=?")
                  .Bind(1, SessionToken(req))
                  .Next();
              res.set_header(
                  "Set-Cookie",
                  "ash_session=; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=0");
              return Json::object();
            }));
  http.Get("/api/me", api([&db](const Request& req, Response&) {
             return CurrentUser(db, req);
           }));
  http.Post("/api/bark", api([&db](const Request& req, Response&) {
              auto user = CurrentUser(db, req);
              auto key = ReadInput(req).at("key").get<std::string>();
              if (!std::regex_match(key, std::regex("[A-Za-z0-9_-]{0,128}")))
                throw HttpError(400, "Enter a valid Bark device key.");
              Transaction tx(db);
              Query(db, "UPDATE users SET bark=? WHERE id=?")
                  .Bind(1, key)
                  .Bind(2, user.at("id").get<int>())
                  .Next();
              if (key.empty())
                Query(db, "DELETE FROM outbox WHERE uid=?")
                    .Bind(1, user.at("id").get<int>())
                    .Next();
              tx.Commit();
              return Json::object();
            }));
  http.Get("/api/users", api([&db](const Request& req, Response&) {
             CurrentUser(db, req, true);
             Json list = Json::array();
             Query row(db, "SELECT id,name,admin FROM users ORDER BY id");
             while (row.Next())
               list.push_back({{"id", row.Number(0)},
                               {"username", row.Text(1)},
                               {"admin", bool(row.Number(2))}});
             return list;
           }));
  http.Post("/api/users", api([&db](const Request& req, Response&) {
              CurrentUser(db, req, true);
              auto b = ReadInput(req);
              AddUser(db, b.at("username"), b.at("password"),
                      b.value("admin", false));
              return Json::object();
            }));
  http.Post(
      R"(/api/users/(\d+)/password)", api([&db](const Request& req, Response&) {
        CurrentUser(db, req, true);
        auto id = req.matches[1].str();
        Transaction tx(db);
        Query(db, "UPDATE users SET hash=? WHERE id=?")
            .Bind(1, HashPassword(ReadInput(req).at("password"), RandomToken()))
            .Bind(2, id)
            .Next();
        if (!sqlite3_changes(db.handle))
          throw HttpError(404, "User not found.");
        Query(db, "DELETE FROM sessions WHERE uid=?").Bind(1, id).Next();
        tx.Commit();
        return Json::object();
      }));
  http.Delete(R"(/api/users/(\d+))", api([&db](const Request& req, Response&) {
                auto user = CurrentUser(db, req, true);
                auto id = req.matches[1].str();
                Query(db, "DELETE FROM users WHERE id=? AND id<>?")
                    .Bind(1, id)
                    .Bind(2, user.at("id").get<int>())
                    .Next();
                if (!sqlite3_changes(db.handle))
                  throw HttpError(
                      400, "User does not exist or is the current user.");
                return Json::object();
              }));
  http.Get("/api/strategies", api([&db](const Request& req, Response&) {
             auto user = CurrentUser(db, req);
             Json list = Json::array();
             Query row(db,
                       "SELECT id,doc FROM strategies WHERE uid=? ORDER BY id");
             row.Bind(1, user.at("id").get<int>());
             while (row.Next()) {
               auto s = Json::parse(row.Text(1));
               s["id"] = row.Number(0);
               list.push_back(std::move(s));
             }
             return list;
           }));
  http.Post("/api/strategies", api([&db](const Request& req, Response&) {
              auto user = CurrentUser(db, req);
              auto s = ash::CreateStrategy(ReadInput(req));
              Query(db, "INSERT INTO strategies(uid,doc) VALUES(?,?)")
                  .Bind(1, user.at("id").get<int>())
                  .Bind(2, s.dump())
                  .Next();
              s["id"] = sqlite3_last_insert_rowid(db.handle);
              return s;
            }));
  http.Post(
      R"(/api/strategies/(\d+)/trades)",
      api([&svc, &db](const Request& req, Response&) {
        auto user = CurrentUser(db, req);
        int uid = user.at("id");
        auto b = ReadInput(req);
        auto nonce = b.at("request_id").get<std::string>();
        if (nonce.empty() || nonce.size() > 128)
          throw HttpError(400, "A valid request ID is required.");
        auto sid = req.matches[1].str();
        Transaction tx(db);
        Query row(db, "SELECT id,doc FROM strategies WHERE id=? AND uid=?");
        row.Bind(1, sid).Bind(2, uid);
        if (!row.Next()) throw HttpError(404, "Strategy not found.");
        auto id = row.Number(0);
        auto s = Json::parse(row.Text(1));
        Query prev(db, "SELECT payload FROM requests WHERE sid=? AND nonce=?");
        prev.Bind(1, id).Bind(2, nonce);
        if (prev.Next()) {
          if (prev.Text(0) != b.dump())
            throw HttpError(409,
                            "Request ID already used for a different trade.");
        } else {
          Query(db, "INSERT INTO requests VALUES(?,?,?)")
              .Bind(1, id)
              .Bind(2, nonce)
              .Bind(3, b.dump())
              .Next();
          auto before = s;
          if (!b.contains("time") && !b.contains("id"))
            b["time"] = market::ShanghaiTimestamp();
          ash::CorrectTrade(s, b);
          svc.Save(id, s);
          if (!b.contains("id") || before.at("orders") != s.at("orders") ||
              before.at("estimated") != s.at("estimated"))
            svc.Notify(uid, before, s, "Trade record updated");
        }
        tx.Commit();
        s["id"] = id;
        return s;
      }));
}

int main() {
  try {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
      throw std::runtime_error("curl init failed");
    const Json settings = LoadSettings();
    Service svc(settings.at("db_path").get_ref<const std::string&>().c_str());
    {
      Query count(svc.db, "SELECT count(*) FROM users");
      count.Next();
      if (!count.Number(0)) {
        if (settings.at("default_password") == "")
          throw std::runtime_error("Set default_password in server.properties before first launch");
        AddUser(svc.db, "admin", settings.at("default_password").get<std::string>(), true);
      }
    }
    httplib::Server http;
    RegisterRoutes(http, svc);
    const auto& web_root = settings.at("web_root").get_ref<const std::string&>();
    if (!web_root.empty() && !http.set_mount_point("/", web_root))
      throw std::runtime_error("Cannot mount configured web_root");
    if (!http.bind_to_port(settings.at("host").get<std::string>(),
                           settings.at("http_port").get<int>()))
      throw std::runtime_error("cannot bind port");
    std::atomic<bool> running{true};
    std::thread polling([&] {
      std::string previous;
      while (running) {
        try {
          auto t = market::ShanghaiTimestamp();
          if (market::IsTradingMinute(t) && t.substr(0, 12) != previous) {
            previous = t.substr(0, 12);
            svc.Tick(t, market::FetchQuote);
          }
        } catch (const std::exception& e) {
          std::cerr << "scheduler: " << e.what() << '\n';
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
      }
    });
    std::thread sending([&] {
      while (running) {
        try {
          if (svc.Deliver(market::PushNotification)) continue;
        } catch (const std::exception& e) {
          std::cerr << "outbox: " << e.what() << '\n';
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
      }
    });
    bool ok = http.listen_after_bind();
    running = false;
    polling.join();
    sending.join();
    curl_global_cleanup();
    return ok ? 0 : 1;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
