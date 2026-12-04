#pragma once

#include <auth/MediaUrlSigner.h>
#include <auth/TokenService.h>
#include <auth/UserStore.h>
#include <crow.h>

#include <optional>
#include <string>
#include <string_view>

namespace server {

class ServerMetrics;

/// Signed media URLs (plan 0023 §6): the signer and the user store they are checked/minted against.
struct MediaUrlContext {
  const auth::MediaUrlSigner* signer{nullptr};
  auth::UserStore* users{nullptr};
};

/// Authenticates `GET`/`HEAD /items/<64 lowercase hex>/content?u=&exp=&sig=` that carries no Authorization header at
/// all (with one, the media parameters are ignored: Bearer only, no fallback). Any of u/exp/sig missing or repeated,
/// a non-decimal exp, an encoded NUL in the query, a bad or expired signature, or a missing/disabled user gives
/// nullopt. On success the claims come from the user store (as for a Bearer token) with `viaMediaUrl` set.
/// Counts one `phto_media_url_auth_total` result when `metrics` is set and at least one of the parameters is present.
/// Throws auth::AuthException when the user store fails.
std::optional<auth::TokenService::Claims> authenticateMediaUrl(
  const crow::request& req, const MediaUrlContext& ctx, ServerMetrics* metrics
);

/// Mints `contentUrl`s for one user: the user lookup is done once, then each URL costs one HMAC.
class MediaUrlMinter {
public:
  /// nullopt when media URLs are disabled (ttl 0) or the user no longer exists.
  static std::optional<MediaUrlMinter> create(const MediaUrlContext& ctx, const std::string& login);

  /// `/items/<id>/content?u=<percent-encoded login>&exp=<exp>&sig=<sig>` (relative; the client appends size/format).
  std::string contentUrl(std::string_view id) const;

private:
  MediaUrlMinter(const auth::MediaUrlSigner& signer, std::string login, uint64_t generation, std::string tag)
    : m_signer(&signer),
      m_login(std::move(login)),
      m_generation(generation),
      m_tag(std::move(tag)) {}

  const auth::MediaUrlSigner* m_signer;
  std::string m_login;
  uint64_t m_generation;
  std::string m_tag;
};

/// Parses `mediaUrls` from the query: absent -> false, `true`/`false` -> that value. Anything else (another value, a
/// repeated parameter, an encoded NUL) is a 400 written to `err` and nullopt.
std::optional<bool> parseMediaUrlsParam(const crow::request& req, crow::response& err);

} // namespace server
