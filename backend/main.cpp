#include "background_workers.hpp"
#include "routes.hpp"
#include "settings.hpp"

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
    Accounts accounts(service.database());
    accounts.EnsureAdmin(settings.at("default_password"));
    Strategies strategies(service);
    EncryptedApi api(service.mutex());

    httplib::Server http;
    api.Configure(http);
    RegisterAccountRoutes(http, api, accounts);
    RegisterStrategyRoutes(http, api, accounts, strategies);
    if (!http.bind_to_port(settings.at("host").get<std::string>(),
                           settings.at("http_port").get<int>())) {
      throw std::runtime_error("cannot bind port");
    }
    LOG_INFO() << "Listening on " << settings.at("host").get<std::string>()
               << ':' << settings.at("http_port").get<int>();

    bool ok;
    {
      BackgroundWorkers workers(service);
      ok = http.listen_after_bind();
    }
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
