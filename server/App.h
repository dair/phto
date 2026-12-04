#pragma once

#include <auth/MediaUrlSigner.h>
#include <config/Config.h>
#include <crow.h>
#include <transcode/TranscodeService.h>

#include <atomic>
#include <chrono>
#include <optional>
#include <thread>

#include "AccessLog.h"
#include "AuthMiddleware.h"
#include "ClientIp.h"
#include "Drain.h"
#include "RenditionContext.h"
#include "ServerMetrics.h"
#include "WarmUp.h"

namespace auth {

class TokenService;
class UserStore;

} // namespace auth

namespace imager {

class Imager;

} // namespace imager

namespace server {

class App {
public:
  App(
    const config::ServerConfig& cfg,
    imager::Imager& imager,
    auth::UserStore& userStore,
    auth::TokenService& tokenService,
    const auth::MediaUrlSigner& mediaSigner,
    const config::AuthConfig& authCfg,
    const config::TranscodeConfig& transcodeCfg
  );
  ~App();

  App(const App&) = delete;
  App& operator=(const App&) = delete;
  App(App&&) = delete;
  App& operator=(App&&) = delete;

  /// Register all routes and the request-size policy. Call before run().
  void registerRoutes();

  /// Configure native TLS from cfg (no-op when tls = false). Requires TLS >= 1.2.
  /// Validates cert/key eagerly; throws std::runtime_error with a clear message.
  void enableTls();

  /// Start the server (blocking until stop() is called from another thread).
  void run();

  /// Graceful shutdown, step 1 (any thread, not async-signal-safe): close the listening socket(s) but keep the
  /// io_contexts running. Requests whose headers were complete before this call finish normally (their responses
  /// carry `Connection: close`); requests that start later get 503 + Retry-After (including /health).
  void beginDrain();

  /// Graceful shutdown, step 3 (after run() returned): TranscodeService::shutdown(deadline). True when there is no
  /// service or every service thread was joined by `deadline`.
  bool shutdownTranscode(std::chrono::steady_clock::time_point deadline);

  /// Graceful shutdown, step 2: waits until no request is in flight (from headers complete to response written or
  /// client gone) or `deadline` passes; true if idle. Idle keep-alive connections do not count. Follow with stop().
  bool waitDrained(std::chrono::steady_clock::time_point deadline);

  /// Stop accepting and reading; started handlers finish, then run() returns. NOT async-signal-safe: call from
  /// a normal thread (imagerd uses a sigwait() watcher thread). run() clears Crow's own SIGINT/SIGTERM handling.
  void stop();

  crow::App<AuthMiddleware>& crow() {
    return m_crow;
  }

private:
  transcode::TranscodeMetrics transcodeMetrics() const;

  const config::ServerConfig& m_cfg;
  imager::Imager& m_imager;
  auth::UserStore& m_userStore;
  auth::TokenService& m_tokenService;
  const auth::MediaUrlSigner& m_mediaSigner;
  const config::AuthConfig& m_authCfg;
  const config::TranscodeConfig& m_transcodeCfg;

  TrustedProxies m_proxies; // before m_log / routes: both hold references to it
  AccessLog m_log;
  ServerMetrics m_metrics;
  DrainGate m_drain;
  std::optional<transcode::TranscodeService> m_transcode; // null when [transcode] is disabled; outlives m_crow
  RenditionContext m_renditions;
  std::optional<WarmUp> m_warm; // library warm-up thread; joined before m_transcode is destroyed
  crow::App<AuthMiddleware> m_crow;
};

} // namespace server
