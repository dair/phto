#pragma once

// Shared fixture of the library warm-up tests (plan 0023 step 10, §8.3, §16.4; plan 0027 TC-E10): a SvcEnv with the
// fake jobs, a synchronous enqueueWarm wrapper and a blocking-submitter thread whose destructor can never hang.

#include <cppunit/TestFixture.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "SvcEnv.h"

namespace svc_test {

using WarmResult = TranscodeService::WarmResult;

/// One enqueueWarm call on its own thread. Its destructor raises the cancel flag, cancelWarm()s and joins, so a
/// failing assertion that leaves the call blocked cannot hang the suite.
class AsyncWarm {
public:
  AsyncWarm(SvcEnv& env, unsigned n, Preset p = Preset::Thumb, SourceFormat s = SourceFormat::Jpeg)
    : m_env(env),
      m_thread([this, n, p, s] {
        m_result = m_env.svc->enqueueWarm(makeId(n), m_env.src(makeId(n)), s, p, m_cancel);
        m_done = true;
      }) {}

  ~AsyncWarm() {
    if (m_thread.joinable()) {
      if (!m_done.load()) {
        m_cancel = true;
        m_env.svc->cancelWarm();
        m_env.abort();
      }
      m_thread.join();
    }
  }

  AsyncWarm(const AsyncWarm&) = delete;
  AsyncWarm& operator=(const AsyncWarm&) = delete;

  bool done() const {
    return m_done.load();
  }

  /// Raises the flag the way WarmUp does: flag first, then cancelWarm() to wake the blocked caller.
  void cancel() {
    m_cancel = true;
    m_env.svc->cancelWarm();
  }

  WarmResult wait() {
    if (m_thread.joinable()) {
      m_thread.join();
    }
    return m_result;
  }

private:
  SvcEnv& m_env;
  std::atomic<bool> m_cancel{false};
  std::atomic<bool> m_done{false};
  WarmResult m_result{WarmResult::Skipped};
  std::thread m_thread;
};

/// Submits the ids [first, last) one after the other on a thread (what WarmUp does): counts the results. Its destructor
/// raises the cancel flag and cancelWarm()s, so a stuck submitter cannot hang the suite.
class Feeder {
public:
  Feeder(SvcEnv& env, unsigned first, unsigned last, Preset p = Preset::Thumb)
    : m_env(env),
      m_thread([this, first, last, p] {
        for (unsigned n = first; n < last; ++n) {
          const auto r = m_env.svc->enqueueWarm(makeId(n), m_env.src(makeId(n)), SourceFormat::Jpeg, p, m_cancel);
          if (r == WarmResult::Queued) {
            ++queued;
          } else if (r == WarmResult::Cancelled) {
            ++cancelled;
            break;
          } else {
            ++skipped;
          }
        }
        m_done = true;
      }) {}

  ~Feeder() {
    if (!m_done.load()) {
      m_cancel = true;
      m_env.svc->cancelWarm();
      m_env.abort();
    }
    m_thread.join();
  }

  Feeder(const Feeder&) = delete;
  Feeder& operator=(const Feeder&) = delete;

  bool done() const {
    return m_done.load();
  }

  std::atomic<unsigned> queued{0}, skipped{0}, cancelled{0};

private:
  SvcEnv& m_env;
  std::atomic<bool> m_cancel{false};
  std::atomic<bool> m_done{false};
  std::thread m_thread;
};

/// Base of the warm-up suites: owns the SvcEnv and offers the common calls.
class WarmFixture: public CppUnit::TestFixture {
public:
  void setUp() override {
    m_env = std::make_unique<SvcEnv>();
  }

  void tearDown() override {
    m_env.reset();
  }

protected:
  std::unique_ptr<SvcEnv> m_env;
  std::atomic<bool> m_noCancel{false};

  WarmResult warm(unsigned n, Preset p = Preset::Thumb, SourceFormat s = SourceFormat::Jpeg, const char* ext = "jpg") {
    return m_env->svc->enqueueWarm(makeId(n), m_env->src(makeId(n), ext), s, p, m_noCancel);
  }

  bool eager(unsigned n) {
    return m_env->svc->enqueueEager(makeId(n), m_env->src(makeId(n)), SourceFormat::Jpeg);
  }

  /// Waits for the warm queue to drain with a watchdog: a hang becomes a failed assertion, not a stuck suite.
  bool warmIdle(int timeoutMs = 10000) {
    std::atomic<bool> done{false};
    std::thread t{[&] {
      m_env->svc->waitWarmIdle();
      done = true;
    }};
    const bool ok = waitUntil([&] { return done.load(); }, timeoutMs);
    if (!ok) {
      m_env->abort(); // wakes anything held so the thread can end
    }
    t.join();
    return ok;
  }

  bool idle() {
    return m_env->svc->waitIdle(std::chrono::steady_clock::now() + std::chrono::seconds{10});
  }

  fs::path derivPath(unsigned n, const char* preset, const char* ext = "jpg") const {
    const std::string id = makeId(n);
    return m_env->cacheDir() / "r1" / id.substr(0, 2) / (id + "." + preset + "." + ext);
  }

  /// The service with `capacity` eager queue entries, one slot, no admission waiters (a held job blocks the worker).
  void startNarrow(std::size_t capacity, unsigned waiting = 0) {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = waiting;
    o.eagerQueueCapacity = capacity;
    m_env->start(o);
  }
};

} // namespace svc_test
