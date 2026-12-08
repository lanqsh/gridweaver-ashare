#include "routes.h"

void RegisterAccountRoutes(httplib::Server& http, EncryptedApi& api,
                           Accounts& accounts) {
  http.Post("/api/login", api.Wrap([&accounts](const Request& request,
                                               Response& response) {
    auto sid = accounts.Login(ReadInput(request));
    response.set_header(
        "Set-Cookie",
        "ash_session=" + sid +
            "; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=604800");
    return Json::object();
  }));

  http.Post("/api/logout",
            api.Wrap([&accounts](const Request& request, Response& response) {
              accounts.Logout(SessionToken(request));
              response.set_header("Set-Cookie",
                                  "ash_session=; Path=/; HttpOnly; Secure; "
                                  "SameSite=Strict; Max-Age=0");
              return Json::object();
            }));

  http.Get("/api/me", api.Wrap([&accounts](const Request& request, Response&) {
    return accounts.CurrentUser(SessionToken(request));
  }));

  http.Post("/api/bark",
            api.Wrap(
                [&accounts](const Request& request, Response&) {
                  auto user = accounts.CurrentUser(SessionToken(request));
                  accounts.SetBark(user.at("id"), ReadInput(request).at("key"));
                  return Json::object();
                },
                [&accounts](const Request& request) {
                  accounts.ConfirmBark(ReadInput(request).at("key"));
                }));

  http.Get("/api/users",
           api.Wrap([&accounts](const Request& request, Response&) {
             accounts.CurrentUser(SessionToken(request), true);
             return accounts.List();
           }));

  http.Post("/api/users",
            api.Wrap([&accounts](const Request& request, Response&) {
              accounts.CurrentUser(SessionToken(request), true);
              auto input = ReadInput(request);
              accounts.AddUser(input.at("username"), input.at("password"),
                               input.value("admin", false));
              return Json::object();
            }));

  http.Post(R"(/api/users/(\d+)/password)",
            api.Wrap([&accounts](const Request& request, Response&) {
              accounts.CurrentUser(SessionToken(request), true);
              accounts.ChangePassword(request.matches[1].str(),
                                      ReadInput(request).at("password"));
              return Json::object();
            }));

  http.Delete(R"(/api/users/(\d+))",
              api.Wrap([&accounts](const Request& request, Response&) {
                auto user = accounts.CurrentUser(SessionToken(request), true);
                accounts.Remove(request.matches[1].str(), user.at("id"));
                return Json::object();
              }));
}

void RegisterStrategyRoutes(httplib::Server& http, EncryptedApi& api,
                            Accounts& accounts, Strategies& strategies) {
  http.Get("/api/strategies", api.Wrap([&accounts, &strategies](
                                           const Request& request, Response&) {
    auto user = accounts.CurrentUser(SessionToken(request));
    return strategies.List(user.at("id"));
  }));

  http.Post("/api/strategies", api.Wrap([&accounts, &strategies](
                                            const Request& request, Response&) {
    auto user = accounts.CurrentUser(SessionToken(request));
    return strategies.Create(user.at("id"), ReadInput(request));
  }));

  http.Post(
      R"(/api/strategies/(\d+)/config)",
      api.Wrap([&accounts, &strategies](const Request& request, Response&) {
        auto user = accounts.CurrentUser(SessionToken(request));
        return strategies.Update(user.at("id"), request.matches[1].str(),
                                 ReadInput(request));
      }));

  http.Post(
      R"(/api/strategies/(\d+)/trades)",
      api.Wrap([&accounts, &strategies](const Request& request, Response&) {
        auto user = accounts.CurrentUser(SessionToken(request));
        return strategies.RecordTrade(user.at("id"), request.matches[1].str(),
                                      ReadInput(request));
      }));

  http.Delete(
      R"(/api/strategies/(\d+))",
      api.Wrap([&accounts, &strategies](const Request& request, Response&) {
        auto user = accounts.CurrentUser(SessionToken(request));
        strategies.Delete(user.at("id"), request.matches[1].str());
        return Json::object();
      }));
}
