#include "request_error.h"

HttpError::HttpError(int status_code, const char* message)
    : std::runtime_error(message), status(status_code) {}
