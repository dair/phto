#pragma once

// Shared fixtures of the auth_media_url_tests executable (plan 0027 §6): constants, a Subject factory and the base64url
// helpers. Test time is always injected through the `now` argument of MediaUrlSigner; nothing here reads a clock.

#include <auth/MediaUrlSigner.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace media_url_test {

inline constexpr std::string_view SECRET = "this-is-a-32-byte-test-secret-ok";
inline constexpr std::string_view OTHER_SECRET = "another-secret-with-32-bytes-xx";
inline const std::string ID1 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
inline const std::string ID2 = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";
inline constexpr uint64_t DAY = 86400;
inline constexpr uint64_t BUCKET = 21600;
inline constexpr uint64_t NOW = 1700000123;          // inside the bucket [1699984800, 1700006400)
inline constexpr uint64_t BUCKET_START = 1699984800; // a multiple of 21600
inline constexpr uint64_t U64_MAX = std::numeric_limits<uint64_t>::max();
inline constexpr std::string_view ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

/// alice, item ID1 (or `id`), generation 1700000000, credential tag "0123456789abcdef".
auth::MediaUrlSigner::Subject subject(std::string_view id = {}, std::string_view login = "alice");

bool isBase64UrlChar(char c);

/// Flips the most significant (always data) bit of the 6-bit value of base64url character `c`.
char flipMsb(char c);

} // namespace media_url_test
