#include "MediaUrl.h"

#include <auth/Validation.h>

#include <charconv>
#include <chrono>
#include <string_view>

#include "Json.h"
#include "ServerMetrics.h"

namespace server {

namespace {

constexpr std::string_view ITEMS_PREFIX = "/items/";
constexpr std::string_view CONTENT_SUFFIX = "/content";

uint64_t unixNow() {
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()
  );
}

/// The item id of `/items/<64 lowercase hex>/content`, or empty.
std::string_view contentRouteId(std::string_view path) {
  if (path.size() != ITEMS_PREFIX.size() + 64 + CONTENT_SUFFIX.size() || !path.starts_with(ITEMS_PREFIX) ||
      !path.ends_with(CONTENT_SUFFIX)) {
    return {};
  }
  const auto id = path.substr(ITEMS_PREFIX.size(), 64);
  return isLowerHex64(id) ? id : std::string_view{};
}

bool hasEncodedNulInQuery(const crow::request& req) {
  const auto q = req.raw_url.find('?');
  return q != std::string::npos && req.raw_url.find("%00", q) != std::string::npos;
}

/// A plain decimal: digits only, no sign, no leading zero (one spelling per value), fits in 64 bits.
bool parseExp(std::string_view s, uint64_t& out) {
  if (s.empty() || s.front() == '0' || s.find_first_not_of("0123456789") != std::string_view::npos) {
    return false;
  }
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
  return ec == std::errc{} && p == s.data() + s.size();
}

void percentEncode(std::string& out, std::string_view s) {
  static constexpr char HEX[] = "0123456789ABCDEF";
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
        c == '_' || c == '~') {
      out += ch;
    } else {
      out += '%';
      out += HEX[c >> 4];
      out += HEX[c & 0xF];
    }
  }
}

} // namespace

std::optional<auth::TokenService::Claims> authenticateMediaUrl(
  const crow::request& req, const MediaUrlContext& ctx, ServerMetrics* metrics
) {
  using Outcome = ServerMetrics::MediaUrlResult;
  if (ctx.signer == nullptr || ctx.users == nullptr) {
    return std::nullopt;
  }
  if ((req.method != crow::HTTPMethod::Get && req.method != crow::HTTPMethod::Head) ||
      req.headers.count("Authorization") != 0) {
    return std::nullopt;
  }
  const std::string_view id = contentRouteId(req.url);
  if (id.empty()) {
    return std::nullopt;
  }
  const auto us = req.url_params.get_list("u", false);
  const auto exps = req.url_params.get_list("exp", false);
  const auto sigs = req.url_params.get_list("sig", false);
  if (us.empty() && exps.empty() && sigs.empty()) {
    return std::nullopt; // no media URL was presented: an ordinary unauthenticated request
  }
  const auto fail = [metrics](Outcome r) -> std::optional<auth::TokenService::Claims> {
    if (metrics != nullptr) {
      metrics->recordMediaUrlAuth(r);
    }
    return std::nullopt;
  };

  uint64_t exp = 0;
  if (!ctx.signer->enabled() || us.size() != 1 || exps.size() != 1 || sigs.size() != 1 || hasEncodedNulInQuery(req) ||
      auth::validateLogin(us[0]) != nullptr || !parseExp(exps[0], exp)) {
    return fail(Outcome::Invalid);
  }
  const std::string login = us[0];
  const auto user = ctx.users->get(login);
  const auto tag = user ? ctx.users->credentialTag(login) : std::nullopt;
  if (!user || !user->enabled || !tag) {
    return fail(Outcome::DisabledUser);
  }
  const auth::MediaUrlSigner::Subject subject{id, login, user->createdAt, *tag};
  switch (ctx.signer->verify(subject, exp, sigs[0], unixNow())) {
    case auth::MediaUrlSigner::Result::Ok:
      break;
    case auth::MediaUrlSigner::Result::Expired:
      return fail(Outcome::Expired);
    case auth::MediaUrlSigner::Result::Invalid:
      return fail(Outcome::Invalid);
  }
  if (metrics != nullptr) {
    metrics->recordMediaUrlAuth(Outcome::Ok);
  }
  auth::TokenService::Claims claims;
  claims.login = login;
  claims.fullName = user->fullName;
  claims.isAdmin = user->isAdmin;
  claims.viaMediaUrl = true;
  return claims;
}

std::optional<MediaUrlMinter> MediaUrlMinter::create(const MediaUrlContext& ctx, const std::string& login) {
  if (ctx.signer == nullptr || ctx.users == nullptr || !ctx.signer->enabled()) {
    return std::nullopt;
  }
  const auto user = ctx.users->get(login);
  const auto tag = user ? ctx.users->credentialTag(login) : std::nullopt;
  if (!user || !tag) {
    return std::nullopt;
  }
  return MediaUrlMinter{*ctx.signer, login, user->createdAt, *tag};
}

std::string MediaUrlMinter::contentUrl(std::string_view id) const {
  const auto minted = m_signer->sign({id, m_login, m_generation, m_tag}, unixNow());
  std::string url{ITEMS_PREFIX};
  url += id;
  url += CONTENT_SUFFIX;
  url += "?u=";
  percentEncode(url, m_login);
  url += "&exp=";
  url += std::to_string(minted->exp);
  url += "&sig=";
  url += minted->sig;
  return url;
}

std::optional<bool> parseMediaUrlsParam(const crow::request& req, crow::response& err) {
  const auto values = req.url_params.get_list("mediaUrls", false);
  if (values.empty()) {
    return false;
  }
  if (hasEncodedNulInQuery(req)) { // Crow decodes values in place: an encoded NUL would truncate one
    err = badRequest("query must not contain NUL bytes");
    return std::nullopt;
  }
  const std::string_view v = values.size() == 1 ? std::string_view{values[0]} : std::string_view{};
  if (v != "true" && v != "false") {
    err = badRequest("mediaUrls must be true or false (given once)");
    return std::nullopt;
  }
  return v == "true";
}

} // namespace server
