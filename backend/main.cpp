#include <curl/curl.h>

#include "background_workers.h"
#include "logger.h"
#include "routes.h"
#include "settings.h"

#define VERSION "1.0.0"

int main() {
  try {
    const auto settings = Settings::Load();
    Logger::GetInstance().Init(settings.log_file, settings.log_level);
    Logger::GetInstance().SetConsoleOutput(false);
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
      throw std::runtime_error("curl init failed");
    }

    Service service(settings.database_path.c_str());
    Accounts accounts(service.db_manager().database(), settings.bark_server_url);
    accounts.EnsureAdmin(settings.default_password);
    Strategies strategies(service);
    EncryptedApi api(service.mutex());

    httplib::Server http;
    api.Configure(http);
    RegisterAccountRoutes(http, api, accounts);
    RegisterStrategyRoutes(http, api, accounts, strategies);
    if (!http.bind_to_port(settings.host, settings.port)) {
      throw std::runtime_error("cannot bind port");
    }
    LOG_NOTICE() << "\n=== START v" << VERSION << " ===\n Listening on " << settings.host << ':' << settings.port;

    bool ok;
    {
      BackgroundWorkers workers(service, settings.bark_server_url);
      ok = http.listen_after_bind();
    }
    curl_global_cleanup();

    if (!ok) {
      LOG_ERROR() << "HTTP listener failed";
    } else {
      LOG_NOTICE() << "HTTP listener stopped";
    }
    return ok ? 0 : 1;
  } catch (const std::exception& e) {
    LOG_FATAL() << e.what();
    return 1;
  }
}
