#pragma once

#include <httplib.h>

#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>

#include "wire_crypto.h"

using Json = nlohmann::json;
using Request = httplib::Request;
using Response = httplib::Response;

std::string SessionToken(const Request& request);

Json ReadInput(const Request& request);

class EncryptedApi {
 public:
  explicit EncryptedApi(std::mutex& mutex);

  void Configure(httplib::Server& http);

  using Handler = std::function<Json(const Request&, Response&)>;

  httplib::Server::Handler Wrap(Handler handler,
                                std::function<void(const Request&)> after = {});

 private:
  std::mutex& mutex_;
  wire::KeyPair server_key;
};
