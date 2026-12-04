#include <httplib.h>

#include <algorithm>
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
#include "logger.h"
#include "market.hpp"
#include "service.hpp"
#include "wire_crypto.h"

using Request = httplib::Request;
using Response = httplib::Response;

struct HttpError : std::runtime_error {
  int status;

  HttpError(int status_code, const char* message)
      : std::runtime_error(message), status(status_code) {}
};

static std::string SessionToken(const Request& request) {
  static const std::regex cookie("(?:^|; *)ash_session=([0-9a-f]{64})(?:;|$)");
  auto cookies = request.get_header_value("Cookie");
  std::smatch match;
  return std::regex_search(cookies, match, cookie) ? match[1].str() : "";
}

static Json CurrentUser(Database& db, const Request& request,
                        bool admin = false) {
  Query row(db,
            "SELECT id,name,admin,bark<>'' FROM users JOIN sessions ON uid=id "
            "WHERE token=? AND expires>unixepoch()");
  row.Bind(1, SessionToken(request));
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

static Json ReadInput(const Request& request) {
  auto body = Json::parse(request.body);
  if (!body.is_object()) {
    throw HttpError(400, "Expected a JSON object.");
  }
  return body;
}

static void AddUser(Database& db, const std::string& name,
                    const std::string& password, bool admin) {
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

static std::string TrimSetting(const std::string& text) {
  auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) {
    return {};
  }
  return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

static Json LoadSettings() {
  Json settings = {{"host", "127.0.0.1"},
                   {"http_port", "8090"},
                   {"db_path", "ashare.db"},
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
  return settings;
}

static void RegisterRoutes(httplib::Server& http, Service& service) {
  auto& db = service.database();
  static const wire::KeyPair server_key;

  http.set_payload_max_length(131072);
  http.set_pre_routing_handler([](const Request& request, Response& response) {
    if (request.path.rfind("/api/", 0) == 0) {
      response.set_header("Cache-Control", "no-store");
    }
    response.set_header("X-Content-Type-Options", "nosniff");
    if (request.get_header_value("Sec-Fetch-Site") == "cross-site") {
      response.status = 403;
      response.set_content(
          R"({"error":"Invalid request origin or content type."})",
          "application/json");
      return httplib::Server::HandlerResponse::Handled;
    }
    return httplib::Server::HandlerResponse::Unhandled;
  });

  http.Get("/api/wire/key", [](const Request&, Response& response) {
    response.set_content(Json{{"publicKey", server_key.PublicKey()}}.dump(),
                         "application/json");
  });

  auto api = [&service](auto handler) {
    return [&service, handler](const Request& encrypted, Response& response) {
      Json result;
      std::optional<wire::Keys> keys;
      const auto binding = encrypted.method + "\n" + encrypted.path;
      try {
        keys.emplace(
            server_key.Server(encrypted.get_header_value("X-Wire-Key")));
        const bool header =
            encrypted.method == "GET" || encrypted.method == "DELETE";
        if (encrypted.target != encrypted.path ||
            encrypted.has_header("Authorization") ||
            encrypted.get_header_value_count("X-Wire-Key") != 1 ||
            encrypted.get_header_value_count("X-Wire-Data") !=
                (header ? 1u : 0u) ||
            (header ? !encrypted.body.empty()
                    : encrypted.get_header_value("Content-Type") !=
                          "text/plain")) {
          throw HttpError(400, "Invalid encrypted request.");
        }

        auto packet = Json::parse(wire::Open(
            keys->rx,
            header ? encrypted.get_header_value("X-Wire-Data") : encrypted.body,
            "gw1/request\n" + binding));
        if (packet.at("query") != "" || packet.at("token") != "") {
          throw HttpError(400, "Unsupported request fields.");
        }

        Request request = encrypted;
        request.body = packet.at("body").get<std::string>();
        if (request.body.size() > 65536 || (header && !request.body.empty())) {
          throw HttpError(400, "Invalid request body.");
        }

        std::lock_guard lock(service.mutex());
        result = handler(request, response);
      } catch (const HttpError& e) {
        response.status = e.status;
        result = {{"error", e.what()}};
      } catch (const std::invalid_argument& e) {
        response.status = 400;
        result = {{"error", e.what()}};
      } catch (const Json::exception&) {
        response.status = 400;
        result = {{"error", "Missing field or invalid field type."}};
      } catch (const std::exception& e) {
        LOG_ERROR() << "API: " << e.what();
        response.status = 500;
        result = {{"error", "Server error."}};
      }

      if (!keys) {
        response.status = 400;
        response.set_content("Invalid encrypted request.", "text/plain");
        return;
      }
      if (response.status < 0) {
        response.status = 200;
      }
      response.set_content(wire::Seal(keys->tx, result.dump(),
                                      "gw1/response\n" + binding + "\n" +
                                          std::to_string(response.status)),
                           "text/plain");
    };
  };

  http.Post(
      "/api/login", api([&db](const Request& request, Response& response) {
        auto input = ReadInput(request);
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
        response.set_header(
            "Set-Cookie",
            "ash_session=" + sid +
                "; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=604800");
        return Json::object();
      }));

  http.Post("/api/logout",
            api([&db](const Request& request, Response& response) {
              Query(db, "DELETE FROM sessions WHERE token=?")
                  .Bind(1, SessionToken(request))
                  .Next();
              response.set_header("Set-Cookie",
                                  "ash_session=; Path=/; HttpOnly; Secure; "
                                  "SameSite=Strict; Max-Age=0");
              return Json::object();
            }));

  http.Get("/api/me", api([&db](const Request& request, Response&) {
             return CurrentUser(db, request);
           }));

  http.Post("/api/bark", api([&db](const Request& request, Response&) {
              auto user = CurrentUser(db, request);
              auto key = ReadInput(request).at("key").get<std::string>();
              if (!std::regex_match(key, std::regex("[A-Za-z0-9_-]{0,128}"))) {
                throw HttpError(400, "Enter a valid Bark device key.");
              }
              Transaction tx(db);
              Query(db, "UPDATE users SET bark=? WHERE id=?")
                  .Bind(1, key)
                  .Bind(2, user.at("id").get<int>())
                  .Next();
              if (key.empty()) {
                Query(db, "DELETE FROM outbox WHERE uid=?")
                    .Bind(1, user.at("id").get<int>())
                    .Next();
              }
              tx.Commit();
              return Json::object();
            }));

  http.Get("/api/users", api([&db](const Request& request, Response&) {
             CurrentUser(db, request, true);
             Json list = Json::array();
             Query row(db, "SELECT id,name,admin FROM users ORDER BY id");
             while (row.Next()) {
               list.push_back({{"id", row.Number(0)},
                               {"username", row.Text(1)},
                               {"admin", bool(row.Number(2))}});
             }
             return list;
           }));

  http.Post("/api/users", api([&db](const Request& request, Response&) {
              CurrentUser(db, request, true);
              auto input = ReadInput(request);
              AddUser(db, input.at("username"), input.at("password"),
                      input.value("admin", false));
              return Json::object();
            }));

  http.Post(R"(/api/users/(\d+)/password)",
            api([&db](const Request& request, Response&) {
              CurrentUser(db, request, true);
              auto id = request.matches[1].str();
              Transaction tx(db);
              Query(db, "UPDATE users SET hash=? WHERE id=?")
                  .Bind(1, HashPassword(ReadInput(request).at("password"),
                                        RandomToken()))
                  .Bind(2, id)
                  .Next();
              if (!sqlite3_changes(db.handle())) {
                throw HttpError(404, "User not found.");
              }
              Query(db, "DELETE FROM sessions WHERE uid=?").Bind(1, id).Next();
              tx.Commit();
              return Json::object();
            }));

  http.Delete(
      R"(/api/users/(\d+))", api([&db](const Request& request, Response&) {
        auto user = CurrentUser(db, request, true);
        auto id = request.matches[1].str();
        Query(db, "DELETE FROM users WHERE id=? AND id<>?")
            .Bind(1, id)
            .Bind(2, user.at("id").get<int>())
            .Next();
        if (!sqlite3_changes(db.handle())) {
          throw HttpError(400, "User does not exist or is the current user.");
        }
        return Json::object();
      }));

  http.Get("/api/strategies", api([&db](const Request& request, Response&) {
             auto user = CurrentUser(db, request);
             Json list = Json::array();
             Query row(db,
                       "SELECT id,doc FROM strategies WHERE uid=? ORDER BY id");
             row.Bind(1, user.at("id").get<int>());
             while (row.Next()) {
               auto strategy = Json::parse(row.Text(1));
               strategy["id"] = row.Number(0);
               list.push_back(std::move(strategy));
             }
             return list;
           }));

  http.Post("/api/strategies", api([&db](const Request& request, Response&) {
              auto user = CurrentUser(db, request);
              auto strategy = ash::CreateStrategy(ReadInput(request));
              Query(db, "INSERT INTO strategies(uid,doc) VALUES(?,?)")
                  .Bind(1, user.at("id").get<int>())
                  .Bind(2, strategy.dump())
                  .Next();
              strategy["id"] = sqlite3_last_insert_rowid(db.handle());
              return strategy;
            }));

  http.Post(R"(/api/strategies/(\d+)/trades)",
            api([&service, &db](const Request& request, Response&) {
              auto user = CurrentUser(db, request);
              int uid = user.at("id");
              auto input = ReadInput(request);
              auto nonce = input.at("request_id").get<std::string>();
              if (nonce.empty() || nonce.size() > 128) {
                throw HttpError(400, "A valid request ID is required.");
              }
              auto sid = request.matches[1].str();
              Transaction tx(db);
              Query row(db,
                        "SELECT id,doc FROM strategies WHERE id=? AND uid=?");
              row.Bind(1, sid).Bind(2, uid);
              if (!row.Next()) {
                throw HttpError(404, "Strategy not found.");
              }
              auto id = row.Number(0);
              auto strategy = Json::parse(row.Text(1));

              Query previous_request(
                  db, "SELECT payload FROM requests WHERE sid=? AND nonce=?");
              previous_request.Bind(1, id).Bind(2, nonce);
              if (previous_request.Next()) {
                if (previous_request.Text(0) != input.dump()) {
                  throw HttpError(
                      409, "Request ID already used for a different trade.");
                }
              } else {
                if (input.contains("expected_status")) {
                  const auto& trades = strategy.at("trades");
                  auto pending = std::find_if(trades.begin(), trades.end(), [&](const Json& trade) {
                    return trade.at("id") == input.at("id");
                  });
                  if (input.at("expected_status") != "simulated" || pending == trades.end() ||
                      pending->at("status") != "simulated") {
                    throw HttpError(409, "This fill is no longer awaiting confirmation.");
                  }
                }
                Query(db, "INSERT INTO requests VALUES(?,?,?)")
                    .Bind(1, id)
                    .Bind(2, nonce)
                    .Bind(3, input.dump())
                    .Next();

                auto before = strategy;
                if (!input.contains("time") && !input.contains("id")) {
                  input["time"] = market::ShanghaiTimestamp();
                }
                ash::CorrectTrade(strategy, input);
                service.Save(id, strategy);
                if (!input.contains("id") ||
                    before.at("orders") != strategy.at("orders") ||
                    before.at("estimated") != strategy.at("estimated")) {
                  service.Notify(uid, before, strategy, "Trade record updated");
                }
              }
              tx.Commit();
              strategy["id"] = id;
              return strategy;
            }));
}

int main() {
  try {
    const Json settings = LoadSettings();
    Logger::GetInstance().Init(settings.at("log_file").get<std::string>(),
                               settings.at("log_level").get<std::string>());
    Logger::GetInstance().SetConsoleOutput(true);
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
      throw std::runtime_error("curl init failed");
    }

    Service service(
        settings.at("db_path").get_ref<const std::string&>().c_str());
    {
      Query count(service.database(), "SELECT count(*) FROM users");
      count.Next();
      if (!count.Number(0)) {
        if (settings.at("default_password") == "") {
          throw std::runtime_error(
              "Set default_password in server.properties before first launch");
        }
        AddUser(service.database(), "admin",
                settings.at("default_password").get<std::string>(), true);
      }
    }

    httplib::Server http;
    RegisterRoutes(http, service);
    if (!http.bind_to_port(settings.at("host").get<std::string>(),
                           settings.at("http_port").get<int>())) {
      throw std::runtime_error("cannot bind port");
    }
    LOG_INFO() << "Listening on " << settings.at("host").get<std::string>()
               << ':' << settings.at("http_port").get<int>();

    std::atomic<bool> running{true};
    std::thread polling([&] {
      std::string previous;
      while (running) {
        try {
          auto timestamp = market::ShanghaiTimestamp();
          if (market::IsTradingMinute(timestamp) &&
              timestamp.substr(0, 12) != previous) {
            previous = timestamp.substr(0, 12);
            LOG_DEBUG() << "Polling quotes for " << previous;
            service.Tick(timestamp, market::FetchQuote);
          }
        } catch (const std::exception& e) {
          LOG_ERROR() << "scheduler: " << e.what();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
      }
    });

    std::thread sending([&] {
      while (running) {
        try {
          if (service.Deliver(market::PushNotification)) {
            continue;
          }
        } catch (const std::exception& e) {
          LOG_ERROR() << "outbox: " << e.what();
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
      }
    });

    bool ok = http.listen_after_bind();
    running = false;
    polling.join();
    sending.join();
    curl_global_cleanup();

    if (!ok) {
      LOG_ERROR() << "HTTP listener failed";
    }
    return ok ? 0 : 1;
  } catch (const std::exception& e) {
    LOG_FATAL() << e.what();
    return 1;
  }
}
