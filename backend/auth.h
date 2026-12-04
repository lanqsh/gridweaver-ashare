#ifndef GRIDWEAVER_ASHARE_BACKEND_AUTH_H_
#define GRIDWEAVER_ASHARE_BACKEND_AUTH_H_

#include <string>

std::string RandomToken();

std::string HashPassword(const std::string& password,
                                const std::string& salt);

bool PasswordMatches(const std::string& password,
                            const std::string& stored);

#endif
