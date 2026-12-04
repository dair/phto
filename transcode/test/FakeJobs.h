#pragma once

// Scriptable replacement for planRendition / runRendition (TranscodeService::Options::plan / run): counts jobs,
// records their order, blocks them on gates (cancellation-aware) and fails them on demand (plan 0023 step 6 tests).
// The source file name stem is the item id, so behaviour can be scripted per id.

#include <transcode/TranscodeService.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "SvcUtil.h"

namespace svc_test {

enum class JobMode {
  Ok,
  PlanOpenFailed,
  PlanCorrupt,
  PlanUnsupported,
  PlanTooLarge,
  RunCorrupt,
  RunOutOfMemory,
  RunEncodeFailed,
  RunRuntimeError,
};

class FakeJobs {
public:
  struct PlanRecord {
    std::string stem;
    transcode::Preset preset;
    transcode::OutputFormat output;
  };

  /// Behaviour per item id and preset; default Ok.
  std::function<JobMode(const std::string&, transcode::Preset)> mode;
  /// Like `mode` but also sees the output format; takes precedence when set.
  std::function<JobMode(const std::string&, transcode::Preset, transcode::OutputFormat)> modeFull;
  /// Memory estimate per item id; default 1000 bytes.
  std::function<std::size_t(const std::string&)> estimate;
  std::size_t outputBytes = 120;

  transcode::TranscodeService::PlanFn planFn();
  transcode::TranscodeService::RunFn runFn();

  /// Jobs of every id (or of `stem`) block inside run() until released; they poll the cancel check and end with
  /// status Cancelled when it fires.
  void holdAll();
  void releaseAll();
  void hold(const std::string& stem);
  void release(const std::string& stem);

  /// Bytes the fake run() produces for `stem`.
  Bytes expectedBytes(const std::string& stem) const;

  /// Waits until `n` runs have started in total.
  bool waitStarted(unsigned n, int timeoutMs = 3000) const;

  std::vector<PlanRecord> plans() const;
  std::vector<std::string> startOrder() const;

  std::atomic<unsigned> planCalls{0};
  std::atomic<unsigned> runStarted{0};
  std::atomic<unsigned> runFinished{0};
  std::atomic<unsigned> running{0};
  std::atomic<unsigned> maxRunning{0};
  std::atomic<unsigned> cancelSeen{0}; ///< runs that ended because the cancel check fired

private:
  JobMode modeFor(const std::string& stem, transcode::Preset p, transcode::OutputFormat f) const;
  bool blocked(const std::string& stem) const;

  mutable std::mutex m_mutex;
  bool m_holdAll = false;
  std::set<std::string> m_held;
  std::vector<PlanRecord> m_plans;
  std::vector<std::string> m_order;
};

} // namespace svc_test
