#pragma once

// Test environment of the TranscodeService suites: temp tree, fake clock, scripted jobs, request helpers and an
// asynchronous get() whose destructor aborts the service so a failing assertion can never leave a thread stuck.

#include <transcode/TranscodeService.h>

#include <atomic>
#include <memory>
#include <thread>

#include "FakeJobs.h"
#include "SvcUtil.h"

namespace svc_test {

using transcode::OutputFormat;
using transcode::Preset;
using transcode::Rendition;
using transcode::SourceFormat;
using transcode::TranscodeResult;
using transcode::TranscodeService;
using transcode::TranscodeStatus;

class SvcEnv {
public:
  SvcEnv() = default;
  ~SvcEnv();
  SvcEnv(const SvcEnv&) = delete;
  SvcEnv& operator=(const SvcEnv&) = delete;

  ScopedDir dir;
  FakeClock clock;
  FakeJobs jobs;
  std::unique_ptr<TranscodeService> svc;

  /// Options wired to the fake jobs and the fake clock: 2 slots, 2 waiters, 1 GiB budget, a huge sweep interval.
  TranscodeService::Options options();
  /// Same, but with the real planRendition / runRendition.
  TranscodeService::Options realOptions();

  void start(const TranscodeService::Options& o);

  void start() {
    start(options());
  }

  fs::path cacheDir() const {
    return dir.path() / "cache";
  }

  /// `<dir>/src/<id>.<ext>`; the file need not exist for the fake jobs.
  fs::path src(const std::string& id, const char* ext = "jpg") const;
  fs::path writeSource(const std::string& id, const Bytes& bytes, const char* ext = "jpg") const;

  TranscodeResult get(
    const std::string& id,
    Preset p = Preset::Thumb,
    OutputFormat f = OutputFormat::Jpeg,
    int deadlineMs = 5000,
    SourceFormat s = SourceFormat::Jpeg
  );

  /// Lets blocked jobs go and cancels what is left (idempotent).
  void abort();
};

/// get() on a thread.
class AsyncGet {
public:
  AsyncGet(
    SvcEnv& env,
    std::string id,
    Preset p = Preset::Thumb,
    OutputFormat f = OutputFormat::Jpeg,
    int deadlineMs = 8000,
    SourceFormat s = SourceFormat::Jpeg
  );
  ~AsyncGet();
  AsyncGet(const AsyncGet&) = delete;
  AsyncGet& operator=(const AsyncGet&) = delete;

  bool done() const {
    return m_done.load();
  }

  const TranscodeResult& wait();

private:
  SvcEnv& m_env;
  TranscodeResult m_result;
  std::atomic<bool> m_done{false};
  std::thread m_thread;
};

} // namespace svc_test
