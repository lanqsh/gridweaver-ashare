#ifndef GRIDWEAVER_ASHARE_BACKEND_WIRE_CRYPTO_H_
#define GRIDWEAVER_ASHARE_BACKEND_WIRE_CRYPTO_H_

#include <sodium.h>

#include <array>
#include <stdexcept>
#include <string>

namespace wire {

using Key = std::array<unsigned char, crypto_kx_SESSIONKEYBYTES>;

struct Keys {
  Key rx{}, tx{};

  ~Keys() {
    sodium_memzero(rx.data(), rx.size());
    sodium_memzero(tx.data(), tx.size());
  }
};

inline std::string Encode(const unsigned char* bytes, size_t size) {
  constexpr int kVariant = sodium_base64_VARIANT_ORIGINAL;
  std::string result(sodium_base64_encoded_len(size, kVariant), '\0');
  sodium_bin2base64(result.data(), result.size(), bytes, size, kVariant);
  result.pop_back();
  return result;
}

inline std::string Decode(const std::string& text) {
  std::string result(text.size(), '\0');
  size_t length = 0;
  if (sodium_base642bin(reinterpret_cast<unsigned char*>(result.data()),
                        result.size(), text.data(), text.size(), nullptr,
                        &length, nullptr,
                        sodium_base64_VARIANT_ORIGINAL) != 0) {
    throw std::invalid_argument("Invalid wire encoding");
  }
  result.resize(length);
  return result;
}

class KeyPair {
 public:
  KeyPair() {
    static const int ready = sodium_init();
    if (ready < 0 || crypto_kx_keypair(pk_.data(), sk_.data()) != 0) {
      throw std::runtime_error("Cannot initialize encryption");
    }
  }

  KeyPair(const KeyPair&) = delete;
  KeyPair& operator=(const KeyPair&) = delete;

  ~KeyPair() { sodium_memzero(sk_.data(), sk_.size()); }

  std::string PublicKey() const { return Encode(pk_.data(), pk_.size()); }

  Keys Client(const std::string& peer) const { return Derive(peer, false); }

  Keys Server(const std::string& peer) const { return Derive(peer, true); }

 private:
  Keys Derive(const std::string& peer, bool server_side) const {
    if (peer.size() !=
        sodium_base64_ENCODED_LEN(crypto_kx_PUBLICKEYBYTES,
                                  sodium_base64_VARIANT_ORIGINAL) -
            1) {
      throw std::invalid_argument("Invalid peer key size");
    }

    auto bytes = Decode(peer);
    if (bytes.size() != pk_.size()) {
      throw std::invalid_argument("Invalid peer key");
    }

    Keys keys;
    auto exchange = server_side ? crypto_kx_server_session_keys
                                : crypto_kx_client_session_keys;
    if (exchange(keys.rx.data(), keys.tx.data(), pk_.data(), sk_.data(),
                 reinterpret_cast<const unsigned char*>(bytes.data())) != 0) {
      throw std::invalid_argument("Invalid peer key");
    }
    return keys;
  }

  std::array<unsigned char, crypto_kx_PUBLICKEYBYTES> pk_{};
  std::array<unsigned char, crypto_kx_SECRETKEYBYTES> sk_{};
};

inline std::string Seal(const Key& key, const std::string& plain,
                        const std::string& aad) {
  constexpr auto kNonceSize = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
  constexpr auto kTagSize = crypto_aead_xchacha20poly1305_ietf_ABYTES;
  std::string packed(kNonceSize + plain.size() + kTagSize, '\0');
  auto bytes = reinterpret_cast<unsigned char*>(packed.data());
  randombytes_buf(bytes, kNonceSize);
  if (crypto_aead_xchacha20poly1305_ietf_encrypt(
          bytes + kNonceSize, nullptr,
          reinterpret_cast<const unsigned char*>(plain.data()), plain.size(),
          reinterpret_cast<const unsigned char*>(aad.data()), aad.size(),
          nullptr, bytes, key.data()) != 0) {
    throw std::runtime_error("Message encryption failed");
  }
  return Encode(bytes, packed.size());
}

inline std::string Open(const Key& key, const std::string& encoded,
                        const std::string& aad) {
  constexpr auto kNonceSize = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
  constexpr auto kTagSize = crypto_aead_xchacha20poly1305_ietf_ABYTES;
  auto packed = Decode(encoded);
  if (packed.size() < kNonceSize + kTagSize) {
    throw std::invalid_argument("Truncated encrypted message");
  }

  auto bytes = reinterpret_cast<const unsigned char*>(packed.data());
  std::string result(packed.size() - kNonceSize - kTagSize, '\0');
  if (crypto_aead_xchacha20poly1305_ietf_decrypt(
          reinterpret_cast<unsigned char*>(result.data()), nullptr, nullptr,
          bytes + kNonceSize, packed.size() - kNonceSize,
          reinterpret_cast<const unsigned char*>(aad.data()), aad.size(), bytes,
          key.data()) != 0) {
    throw std::invalid_argument("Message authentication failed");
  }
  return result;
}

}  // namespace wire

#endif
