#include "encrypted_api.h"

#include <optional>
#include <regex>

#include "logger.h"
#include "request_error.h"

std::string SessionToken(const Request& request) {
  static const std::regex cookie("(?:^|; *)ash_session=([0-9a-f]{64})(?:;|$)");
  auto cookies = request.get_header_value("Cookie");
  std::smatch match;
  return std::regex_search(cookies, match, cookie) ? match[1].str() : "";
}

Json ReadInput(const Request& request) {
  auto body = Json::parse(request.body);
  if (!body.is_object()) {
    throw HttpError(400, "Expected a JSON object.");
  }
  return body;
}

EncryptedApi::EncryptedApi(std::mutex& mutex) : mutex_(mutex) {}

void EncryptedApi::Configure(httplib::Server& http) {
  http.set_payload_max_length(131072);
  http.set_logger([](const Request& request, const Response& response) {
    const auto level = response.status >= 500 ? LogLevel::kError
                       : response.status >= 400 ? LogLevel::kWarning
                                                : LogLevel::kDebug;
    LOG("http", level) << request.method << ' '
                       << (request.matches.empty() ? "<unmatched>" : request.path)
                       << " status=" << response.status;
  });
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

  http.Get("/api/wire/key", [this](const Request&, Response& response) {
    response.set_content(Json{{"publicKey", server_key.PublicKey()}}.dump(),
                         "application/json");
  });
}

httplib::Server::Handler EncryptedApi::Wrap(
    Handler handler, std::function<void(const Request&)> after) {
  return [this, handler, after](const Request& encrypted, Response& response) {
    Json result;
    std::optional<wire::Keys> keys;
    const auto binding = encrypted.method + "\n" + encrypted.path;
    try {
      keys.emplace(server_key.Server(encrypted.get_header_value("X-Wire-Key")));
      const bool header =
          encrypted.method == "GET" || encrypted.method == "DELETE";
      if (encrypted.target != encrypted.path ||
          encrypted.has_header("Authorization") ||
          encrypted.get_header_value_count("X-Wire-Key") != 1 ||
          encrypted.get_header_value_count("X-Wire-Data") !=
              (header ? 1u : 0u) ||
          (header
               ? !encrypted.body.empty()
               : encrypted.get_header_value("Content-Type") != "text/plain")) {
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

      {
        std::lock_guard lock(mutex_);
        result = handler(request, response);
      }
      if (after) {
        after(request);
      }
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
}
