#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace config {

struct TargetConfig {
  std::filesystem::path root;     ///< Storage root directory
  std::filesystem::path database; ///< SQLite database file path
};

struct ServerConfig {
  std::string bind = "0.0.0.0";                        ///< [server].bind
  uint16_t port = 8443;                                ///< [server].port
  bool tls = false;                                    ///< [server].tls
  std::filesystem::path tlsCert;                       ///< [server].tls_cert
  std::filesystem::path tlsKey;                        ///< [server].tls_key
  uint32_t threads = 0;                                ///< [server].threads (0 = hardware_concurrency)
  uint64_t maxUploadBytes = 4ULL * 1024 * 1024 * 1024; ///< [server].max_upload_mb (MB -> bytes)
  std::vector<std::string> trustedProxies; ///< [server].trusted_proxies (IPs/CIDRs; empty = ignore X-Forwarded-For)
  bool accessLog = true;                   ///< [server].access_log
  std::string accessLogFormat = "text";    ///< [server].access_log_format ("text" | "json")
  uint32_t drainTimeoutSeconds = 30;       ///< [server].drain_timeout_s (1..3600)
};

struct AuthConfig {
  std::filesystem::path database;      ///< [auth].database
  std::string jwtSecret;               ///< [auth].jwt_secret (inline, discouraged)
  std::filesystem::path jwtSecretFile; ///< [auth].jwt_secret_file (preferred)
  uint32_t tokenTtlSeconds = 43200;    ///< [auth].token_ttl_seconds (12h)
  std::string issuer = "phto";         ///< [auth].issuer
  uint32_t pbkdf2Iterations = 310000;  ///< [auth].pbkdf2_iterations
  uint32_t lockoutSeconds = 900;       ///< [auth].lockout_seconds (1..86400)
  uint32_t maxLoginFailures = 5;       ///< [auth].max_login_failures (1..1000), per login
  uint32_t maxIpFailures = 20;         ///< [auth].max_ip_failures (1..100000), per client IP
  uint32_t mediaUrlTtlSeconds = 86400; ///< [auth].media_url_ttl_s (0..31536000; 0 disables media URLs)
};

/// [transcode] section (plan 0023 §10). Types and ranges are checked by loadConfig; the semantic and filesystem
/// checks (cache_dir, thread budget) by validateTranscode, which only the daemon calls.
struct TranscodeConfig {
  bool enabled = false;               ///< [transcode].enabled (an absent section is disabled: no cache_dir needed)
  std::filesystem::path cacheDir;     ///< [transcode].cache_dir (required when enabled)
  uint32_t cacheMaxMb = 20480;        ///< [transcode].cache_max_mb (1..16777216)
  uint32_t maxConcurrent = 2;         ///< [transcode].max_concurrent (1..64)
  uint32_t maxWaiting = 4;            ///< [transcode].max_waiting (0..256)
  uint32_t waitTimeoutMs = 10000;     ///< [transcode].wait_timeout_ms (1..600000)
  uint32_t jobTimeoutMs = 30000;      ///< [transcode].job_timeout_ms (1..3600000)
  uint32_t maxMemoryMb = 1024;        ///< [transcode].max_memory_mb (1..1048576)
  uint32_t maxSourceMegapixels = 100; ///< [transcode].max_source_megapixels (1..10000)
  bool eagerThumbnails = true;        ///< [transcode].eager_thumbnails
};

struct AppConfig {
  std::vector<TargetConfig> targets; ///< At least one required

  /// Per-extension maximum file size in bytes.
  /// Key: lowercase extension without dot (e.g. "jpg", "mov").
  /// Value: maximum size in bytes. Files exceeding their format's limit are
  /// rejected without processing. Populated with compiled defaults merged with
  /// any user overrides from the [file_size_limits] config section.
  std::unordered_map<std::string, uint64_t> fileSizeLimits;

  ServerConfig server;       ///< [server] section (optional; offline tools ignore it)
  AuthConfig auth;           ///< [auth] section (optional; offline tools ignore it)
  TranscodeConfig transcode; ///< [transcode] section (optional; offline tools ignore it)
};

/// Parse config from a TOML file. Throws std::runtime_error on missing/invalid fields.
AppConfig loadConfig(const std::filesystem::path& configPath);

/// Daemon-only startup check of an enabled [transcode] section; no-op when disabled. Throws std::runtime_error
/// ("Config [transcode]: ...", handled like any config error: exit 2) when
///  - cache_dir is empty, does not exist, is not a directory, or is not writable (access W_OK|X_OK);
///  - the canonical cache_dir (symlinks resolved) equals, lies inside, or contains any target root;
///  - max_concurrent + max_waiting >= the effective worker count ([server].threads, 0 = `hardwareThreads`).
/// Offline tools (imagestore, imageradmin) never call it, so a cache_dir owned by another user does not matter to them.
void validateTranscode(const AppConfig& cfg, unsigned hardwareThreads = 0);

} // namespace config
