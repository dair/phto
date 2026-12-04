#include "MediaUrlSigner.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <stdexcept>

namespace auth {

namespace {

constexpr std::string_view KEY_LABEL = "phto media url v1";
constexpr size_t MAC_BYTES = 16; // 128 bits of the HMAC-SHA256 output

std::array<uint8_t, 32> hmacSha256(const void* key, size_t keyLen, std::string_view data) {
  std::array<uint8_t, 32> out{};
  unsigned int len = 0;
  if (HMAC(
        EVP_sha256(),
        key,
        static_cast<int>(keyLen),
        reinterpret_cast<const unsigned char*>(data.data()),
        data.size(),
        out.data(),
        &len
      ) == nullptr ||
      len != out.size()) {
    throw std::runtime_error("HMAC-SHA256 failed");
  }
  return out;
}

/// base64url without padding (RFC 4648 §5) of `n` bytes.
std::string base64Url(const uint8_t* p, size_t n) {
  static constexpr char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::string out;
  out.reserve((n * 4 + 2) / 3);
  size_t i = 0;
  for (; i + 3 <= n; i += 3) {
    const uint32_t v = (uint32_t{p[i]} << 16) | (uint32_t{p[i + 1]} << 8) | p[i + 2];
    out += ALPHABET[v >> 18];
    out += ALPHABET[(v >> 12) & 63];
    out += ALPHABET[(v >> 6) & 63];
    out += ALPHABET[v & 63];
  }
  if (n - i == 1) {
    const uint32_t v = uint32_t{p[i]} << 16;
    out += ALPHABET[v >> 18];
    out += ALPHABET[(v >> 12) & 63];
  } else if (n - i == 2) {
    const uint32_t v = (uint32_t{p[i]} << 16) | (uint32_t{p[i + 1]} << 8);
    out += ALPHABET[v >> 18];
    out += ALPHABET[(v >> 12) & 63];
    out += ALPHABET[(v >> 6) & 63];
  }
  return out;
}

} // namespace

MediaUrlSigner::MediaUrlSigner(std::string_view jwtSecret, uint32_t ttlSeconds)
  : m_ttl(ttlSeconds),
    m_bucket(std::max<uint32_t>(1, std::min(MAX_BUCKET_SECONDS, ttlSeconds / 4))) {
  m_key = hmacSha256(jwtSecret.data(), jwtSecret.size(), KEY_LABEL);
}

std::string MediaUrlSigner::mac(const Subject& s, uint64_t exp) const {
  std::string msg;
  msg.reserve(160);
  msg += "content\n";
  msg += s.id;
  msg += '\n';
  msg += s.login;
  msg += '\n';
  msg += std::to_string(exp);
  msg += '\n';
  msg += std::to_string(s.generation);
  msg += '\n';
  msg += s.credentialTag;
  const auto full = hmacSha256(m_key.data(), m_key.size(), msg);
  return base64Url(full.data(), MAC_BYTES);
}

std::optional<MediaUrlSigner::Signed> MediaUrlSigner::sign(const Subject& subject, uint64_t now) const {
  if (!enabled()) {
    return std::nullopt;
  }
  const uint64_t exp = now / m_bucket * m_bucket + m_ttl;
  return Signed{exp, mac(subject, exp)};
}

MediaUrlSigner::Result MediaUrlSigner::verify(
  const Subject& subject, uint64_t exp, std::string_view sig, uint64_t now
) const {
  // A '\n' in a field would let one message be read as another; ids and logins never contain one.
  const auto clean = [](std::string_view v) {
    return v.find('\n') == std::string_view::npos;
  };
  if (!enabled() || sig.size() != SIG_CHARS || !clean(subject.id) || !clean(subject.login) ||
      !clean(subject.credentialTag)) {
    return Result::Invalid;
  }
  const std::string expected = mac(subject, exp);
  if (CRYPTO_memcmp(expected.data(), sig.data(), SIG_CHARS) != 0) {
    return Result::Invalid;
  }
  // `exp - now` cannot underflow: `now >= exp` is handled first.
  if (now >= exp || exp - now > uint64_t{m_ttl} + m_bucket) {
    return Result::Expired;
  }
  return Result::Ok;
}

} // namespace auth
