#include "SvcEnv.h"

#include <cppunit/extensions/HelperMacros.h>

namespace svc_test {

using std::chrono::milliseconds;

SvcEnv::~SvcEnv() {
  abort();
  svc.reset();
}

TranscodeService::Options SvcEnv::options() {
  TranscodeService::Options o;
  o.cacheDir = cacheDir();
  o.maxConcurrent = 2;
  o.maxWaiting = 2;
  o.eagerThumbnails = true;
  o.sweepInterval = std::chrono::hours{24};
  o.now = clock.fn();
  o.plan = jobs.planFn();
  o.run = jobs.runFn();
  fs::create_directories(dir.path() / "src");
  return o;
}

TranscodeService::Options SvcEnv::realOptions() {
  auto o = options();
  o.plan = nullptr;
  o.run = nullptr;
  return o;
}

void SvcEnv::start(const TranscodeService::Options& o) {
  svc = std::make_unique<TranscodeService>(o);
  // Startup scan/sweep run on a cache thread; a request that overlaps the scan makes the byte/file gauges depend on
  // thread scheduling (the scan adds what it finds to what the publish already counted). Tests that are not about the
  // scan begin from the settled state, so they hold under any CPU load.
  CPPUNIT_ASSERT(svc->waitIdle(std::chrono::steady_clock::now() + std::chrono::seconds{30}));
}

fs::path SvcEnv::src(const std::string& id, const char* ext) const {
  return dir.path() / "src" / (id + "." + ext);
}

fs::path SvcEnv::writeSource(const std::string& id, const Bytes& bytes, const char* ext) const {
  const fs::path p = src(id, ext);
  writeFile(p, bytes);
  return p;
}

TranscodeResult SvcEnv::get(const std::string& id, Preset p, OutputFormat f, int deadlineMs, SourceFormat s) {
  const char* ext = s == SourceFormat::Png    ? "png"
                    : s == SourceFormat::Heic ? "heic"
                    : s == SourceFormat::Nef  ? "nef"
                                              : "jpg";
  return svc->get(
    id, src(id, ext), s, Rendition::derivative(p, f), std::chrono::steady_clock::now() + milliseconds{deadlineMs}
  );
}

void SvcEnv::abort() {
  jobs.releaseAll();
  if (svc) {
    svc->beginShutdown();
  }
}

AsyncGet::AsyncGet(SvcEnv& env, std::string id, Preset p, OutputFormat f, int deadlineMs, SourceFormat s)
  : m_env(env),
    m_thread([this, id = std::move(id), p, f, deadlineMs, s] {
      m_result = m_env.get(id, p, f, deadlineMs, s);
      m_done = true;
    }) {}

AsyncGet::~AsyncGet() {
  if (m_thread.joinable()) {
    if (!m_done.load()) {
      m_env.abort();
    }
    m_thread.join();
  }
}

const TranscodeResult& AsyncGet::wait() {
  if (m_thread.joinable()) {
    m_thread.join();
  }
  return m_result;
}

} // namespace svc_test
