#ifndef GRIDWEAVER_ASHARE_BACKEND_AUTH_HPP_
#define GRIDWEAVER_ASHARE_BACKEND_AUTH_HPP_

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <array>
#include <stdexcept>
#include <string>

inline std::string HexBytes(const unsigned char* data, size_t size) {
  constexpr char kHexDigits[] = "0123456789abcdef";
  std::string result;
  for (size_t i = 0; i < size; ++i) {
    result += kHexDigits[data[i] >> 4];
    result += kHexDigits[data[i] & 15];
  }
  return result;
}

inline std::string RandomToken() {
  std::array<unsigned char, 32> bytes{};
  if (RAND_bytes(bytes.data(), bytes.size()) != 1) {
    throw std::runtime_error("random generator failed");
  }
  return HexBytes(bytes.data(), bytes.size());
}

inline std::string HashPassword(const std::string& password,
                                const std::string& salt) {
  if (password.size() < 8 || password.size() > 256) {
    throw std::invalid_argument("Passwords must be 8 to 256 bytes long.");
  }

  std::array<unsigned char, 32> hash{};
  if (!PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                         reinterpret_cast<const unsigned char*>(salt.data()),
                         static_cast<int>(salt.size()), 600000, EVP_sha256(),
                         hash.size(), hash.data())) {
    throw std::runtime_error("password hashing failed");
  }
  return salt + ":" + HexBytes(hash.data(), hash.size());
}

inline bool PasswordMatches(const std::string& password,
                            const std::string& stored) {
  if (password.size() < 8 || password.size() > 256) {
    return false;
  }

  auto candidate = HashPassword(password, stored.substr(0, stored.find(':')));
  return candidate.size() == stored.size() &&
         CRYPTO_memcmp(candidate.data(), stored.data(), stored.size()) == 0;
}

#endif
