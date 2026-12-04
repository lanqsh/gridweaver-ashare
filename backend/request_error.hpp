#pragma once

#include <stdexcept>

struct HttpError : std::runtime_error {
  int status;

  HttpError(int status_code, const char* message)
      : std::runtime_error(message), status(status_code) {}
};
