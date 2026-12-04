#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace auth {

/// Signed, expiring capability for `GET /items/{id}/content` (plan 0023 §6, option A).
///
/// key  = HMAC-SHA256(jwtSecret, "phto media url v1")  (no extra secret: rotating the JWT secret revokes every URL)
/// sig  = base64url-no-padding(first 16 bytes of HMAC-SHA256(key,
///          "content\n" id "\n" login "\n" exp "\n" generation "\n" credentialTag))        (22 characters)
/// exp  = floor(now / bucket) * bucket + ttl; bucket = max(1, min(21600, ttl / 4)), so a URL is identical for one
///        bucket and valid for more than ttl - bucket seconds.
///
/// `generation` (the user's createdAt) and `credentialTag` (UserStore::credentialTag) are looked up from the user
/// store by the caller, which makes a URL die with the user (deleted, recreated, password changed). The class itself
/// is immutable and thread-safe.
class MediaUrlSigner {
public:
  static constexpr size_t SIG_CHARS = 22;
  static constexpr uint32_t MAX_BUCKET_SECONDS = 21600;

  /// ttlSeconds == 0 disables the signer: sign() returns nullopt and verify() returns Invalid.
  MediaUrlSigner(std::string_view jwtSecret, uint32_t ttlSeconds);

  bool enabled() const noexcept {
    return m_ttl != 0;
  }

  uint32_t ttlSeconds() const noexcept {
    return m_ttl;
  }

  uint32_t bucketSeconds() const noexcept {
    return m_bucket;
  }

  /// What a signature binds, apart from the expiry. `id` is the 64-hex item id.
  struct Subject {
    std::string_view id;
    std::string_view login;
    uint64_t generation{0};
    std::string_view credentialTag;
  };

  struct Signed {
    uint64_t exp;
    std::string sig;
  };

  /// Signature for the expiry bucket containing `now` (unix seconds). nullopt when disabled.
  std::optional<Signed> sign(const Subject& subject, uint64_t now) const;

  enum class Result {
    Ok,
    Expired, ///< authentic, but `now >= exp` or `exp > now + ttl + bucket`
    Invalid, ///< disabled, malformed or wrong signature
  };

  /// Constant-time signature check first (CRYPTO_memcmp), then the expiry window: valid iff
  /// `now < exp && exp <= now + ttl + bucket`.
  Result verify(const Subject& subject, uint64_t exp, std::string_view sig, uint64_t now) const;

private:
  std::string mac(const Subject& subject, uint64_t exp) const;

  std::array<uint8_t, 32> m_key{};
  uint32_t m_ttl;
  uint32_t m_bucket;
};

} // namespace auth
