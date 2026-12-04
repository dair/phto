#include "App.h"

#include <auth/TokenService.h>
#include <auth/UserStore.h>
#include <imager/Imager.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <sys/stat.h>
#include <transcode/DerivativeCache.h>

#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "AuthRoutes.h"
#include "ItemRoutes.h"
#include "Json.h"
#include "TagRoutes.h"
#include "Upload.h"
#include "UserRoutes.h"
#include "WarmRoutes.h"

namespace server {

App::App(
  const config::ServerConfig& cfg,
  imager::Imager& imager,
  auth::UserStore& userStore,
  auth::TokenService& tokenService,
  const auth::MediaUrlSigner& mediaSigner,
  const config::AuthConfig& authCfg,
  const config::TranscodeConfig& transcodeCfg
)
  : m_cfg(cfg),
    m_imager(imager),
    m_userStore(userStore),
    m_tokenService(tokenService),
    m_mediaSigner(mediaSigner),
    m_authCfg(authCfg),
    m_transcodeCfg(transcodeCfg),
    m_proxies(TrustedProxies::parse(cfg.trustedProxies)), // throws std::invalid_argument on a bad entry
    m_log(cfg.accessLog, m_proxies, AccessLog::parseFormat(cfg.accessLogFormat).value_or(AccessLog::Format::Text)) {
  // Wire TokenService into the middleware so it can verify tokens.
  auto& mw = m_crow.get_middleware<AuthMiddleware>();
  mw.service = &m_tokenService;
  mw.users = &m_userStore;
  mw.accessLog = &m_log;
  mw.metrics = &m_metrics;
  mw.media = MediaUrlContext{&m_mediaSigner, &m_userStore};

  if (transcodeCfg.enabled) {
    constexpr uint64_t MIB = uint64_t{1} << 20;
    transcode::TranscodeService::Options o;
    o.cacheDir = transcodeCfg.cacheDir;
    o.cacheMaxBytes = uint64_t{transcodeCfg.cacheMaxMb} * MIB;
    o.maxConcurrent = transcodeCfg.maxConcurrent;
    o.maxWaiting = transcodeCfg.maxWaiting;
    o.maxMemoryBytes = uint64_t{transcodeCfg.maxMemoryMb} * MIB;
    o.maxSourcePixels = uint64_t{transcodeCfg.maxSourceMegapixels} * 1'000'000;
    o.jobTimeout = std::chrono::milliseconds{transcodeCfg.jobTimeoutMs};
    o.eagerThumbnails = transcodeCfg.eagerThumbnails;
    m_transcode.emplace(std::move(o)); // throws std::runtime_error when the cache directory is unusable
    m_renditions.service = &*m_transcode;
  }
  m_renditions.config = &m_transcodeCfg;
  m_renditions.metrics = &m_metrics;
  m_warm.emplace(m_imager, m_renditions.service);
}

App::~App() = default;

void App::registerRoutes() {
  CROW_ROUTE(m_crow, "/health")
  ([]() {
    crow::response res{200, R"({"status":"ok"})"};
    res.set_header("Content-Type", "application/json");
    return res;
  });

  // GET /stats — library size counters (authenticated).
  CROW_ROUTE(m_crow, "/stats").methods(crow::HTTPMethod::Get)([this](const crow::request& req) {
    const auto claims = requireAuth(m_crow, req);
    if (!claims) {
      return unauthorized("authentication required");
    }
    try {
      const auto images = m_imager.imageCountChecked();
      const auto tags = m_imager.tagCountChecked();
      if (!images || !tags) {
        CROW_LOG_ERROR << "GET /stats: count failed (database error)";
        return internalError();
      }
      crow::json::wvalue body;
      body["imageCount"] = *images;
      body["tagCount"] = *tags;
      if (claims->isAdmin) {
        const auto snap = m_metrics.snapshot();
        body["server"] = serverJson(snap);
        body["transcode"] = transcodeJson(m_transcode.has_value(), transcodeMetrics(), snap);
        body["transcode"]["warm"] = warmJson(m_warm->status());
        body["library"] = libraryJson(m_imager.metrics().snapshot());
      }
      return jsonOk(200, body);
    } catch (const std::exception& e) {
      CROW_LOG_ERROR << "GET /stats threw: " << e.what();
      return internalError();
    }
  });

  // GET /metrics — Prometheus text exposition format 0.0.4 (admin Bearer token).
  CROW_ROUTE(m_crow, "/metrics").methods(crow::HTTPMethod::Get)([this](const crow::request& req) {
    crow::response res;
    if (!requireAdmin(m_crow, req, res)) {
      return res;
    }
    try {
      crow::response ok{200, prometheusText(m_metrics.snapshot(), m_imager.metrics().snapshot(), transcodeMetrics())};
      ok.set_header("Content-Type", "text/plain; version=0.0.4; charset=utf-8");
      return ok;
    } catch (const std::exception& e) {
      CROW_LOG_ERROR << "GET /metrics threw: " << e.what();
      return internalError();
    }
  });

  // GET /capabilities — what renditions this server offers (any authenticated user).
  CROW_ROUTE(m_crow, "/capabilities").methods(crow::HTTPMethod::Get)([this](const crow::request& req) {
    if (!requireAuth(m_crow, req)) {
      return unauthorized("authentication required");
    }
    crow::json::wvalue body;
    body["image"]["formats"] = std::vector<std::string>{"image/jpeg", "image/png"};
    body["image"]["sizes"]["thumb"] = 512;
    body["image"]["sizes"]["preview"] = 2048;
    body["image"]["revision"] = std::string{transcode::DerivativeCache::PIPELINE_REVISION};
    body["image"]["enabled"] = m_transcode.has_value();
    body["video"]["transcode"] = false;
    body["mediaUrls"]["enabled"] = m_mediaSigner.enabled();
    body["mediaUrls"]["ttlSeconds"] = m_mediaSigner.ttlSeconds();
    return jsonOk(200, body);
  });

  registerAuthRoutes(m_crow, m_userStore, m_tokenService, m_authCfg, m_proxies);
  registerUserRoutes(m_crow, m_userStore, m_authCfg.pbkdf2Iterations);
  registerItemRoutes(m_crow, m_imager, m_renditions, MediaUrlContext{&m_mediaSigner, &m_userStore});
  registerTagRoutes(m_crow, m_imager);
  registerWarmRoutes(m_crow, *m_warm);
  installRequestPolicy(m_crow, m_cfg.maxUploadBytes, m_log, m_drain, m_cfg.drainTimeoutSeconds);
}

namespace {

std::string sslError() {
  char buf[256] = {};
  const unsigned long e = ERR_get_error();
  if (e == 0) {
    return "unknown OpenSSL error";
  }
  ERR_error_string_n(e, buf, sizeof buf);
  return buf;
}

} // namespace

void App::enableTls() {
  if (!m_cfg.tls) {
    return;
  }
  if (m_cfg.tlsCert.empty() || m_cfg.tlsKey.empty()) {
    throw std::runtime_error("tls = true requires [server].tls_cert and [server].tls_key");
  }
  struct stat st{};
  if (::stat(m_cfg.tlsCert.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    throw std::runtime_error("tls_cert is missing or not a regular file: " + m_cfg.tlsCert.string());
  }
  if (::stat(m_cfg.tlsKey.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    throw std::runtime_error("tls_key is missing or not a regular file: " + m_cfg.tlsKey.string());
  }
  // Same stance as jwt_secret_file: a private key must not be world-readable.
  if ((st.st_mode & S_IROTH) != 0) {
    throw std::runtime_error("tls_key must not be readable by others (chmod 600): " + m_cfg.tlsKey.string());
  }

  // Own context instead of Crow's ssl_file(): lets us set the minimum protocol and
  // report OpenSSL errors. Chain loader accepts both a single cert and a full chain.
  asio::ssl::context ctx{asio::ssl::context::tls_server};
  SSL_CTX* h = ctx.native_handle();
  ctx.set_options(
    asio::ssl::context::default_workarounds | asio::ssl::context::no_sslv2 | asio::ssl::context::no_sslv3
  );
  if (SSL_CTX_set_min_proto_version(h, TLS1_2_VERSION) != 1) {
    throw std::runtime_error("cannot set minimum TLS version: " + sslError());
  }
  ERR_clear_error();
  if (SSL_CTX_use_certificate_chain_file(h, m_cfg.tlsCert.c_str()) != 1) {
    throw std::runtime_error("cannot load tls_cert " + m_cfg.tlsCert.string() + ": " + sslError());
  }
  if (SSL_CTX_use_PrivateKey_file(h, m_cfg.tlsKey.c_str(), SSL_FILETYPE_PEM) != 1) {
    throw std::runtime_error("cannot load tls_key " + m_cfg.tlsKey.string() + ": " + sslError());
  }
  if (SSL_CTX_check_private_key(h) != 1) {
    throw std::runtime_error("tls_key does not match tls_cert: " + sslError());
  }
  m_crow.ssl(std::move(ctx));
}

void App::run() {
  uint32_t threads = m_cfg.threads ? m_cfg.threads : std::thread::hardware_concurrency();
  m_crow.bindaddr(m_cfg.bind).port(m_cfg.port).multithreaded().concurrency(threads).signal_clear().run();
}

void App::beginDrain() {
  m_drain.begin();       // before closing the listener: anything that starts from now on gets 503
  m_warm->requestStop(); // stops listing and submitting; the thread is joined by shutdownTranscode()
  if (m_transcode) {
    m_transcode->beginShutdown(); // soft stop: running interactive jobs finish (200), waiters get 503, eager/warm work is dropped
  }
  m_crow.stop_accepting();
}

bool App::shutdownTranscode(std::chrono::steady_clock::time_point deadline) {
  const bool warmJoined = m_warm->shutdown(deadline); // before the service: it waits for the worker
  return (!m_transcode || m_transcode->shutdown(deadline)) && warmJoined;
}

transcode::TranscodeMetrics App::transcodeMetrics() const {
  transcode::TranscodeMetrics m = m_transcode ? m_transcode->snapshot() : transcode::TranscodeMetrics{};
  m.warmRunning = m_warm->status().state == WarmUp::State::Running ? 1 : 0;
  return m;
}

bool App::waitDrained(std::chrono::steady_clock::time_point deadline) {
  return m_drain.waitIdle(deadline);
}

void App::stop() {
  m_crow.stop();
}

} // namespace server
