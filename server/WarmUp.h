#pragma once

#include <crow/json.h>
#include <transcode/types/Preset.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>

namespace imager {

class Imager;

} // namespace imager

namespace transcode {

class TranscodeService;

} // namespace transcode

namespace server {

/// Library warm-up (plan 0023 §16.4): one background thread pages through the whole library and feeds the image
/// items to TranscodeService::enqueueWarm (blocking, backpressure), then waits for the queued jobs to complete.
/// One run at a time; the state is in memory only. Thread-safe.
class WarmUp {
public:
  enum class State {
    Disabled, ///< transcoding is off
    Idle,     ///< never run since start
    Running,
    Done,
    Cancelled,
    Failed, ///< the library listing failed (not individual renditions)
  };

  struct Status {
    State state{State::Idle};
    transcode::Preset size{transcode::Preset::Thumb};
    uint64_t scanned{0};   ///< items listed
    uint64_t queued{0};    ///< image items submitted to the eager worker
    uint64_t generated{0}; ///< worker outcomes of this run
    uint64_t skipped{0};   ///< already cached / negative-cached / not an image
    uint64_t failed{0};
    std::optional<int64_t> startedAt;  ///< epoch seconds
    std::optional<int64_t> finishedAt; ///< epoch seconds
  };

  enum class StartResult {
    Started,
    AlreadyRunning,
    Disabled,
  };

  /// `service` null = transcoding disabled. Both must outlive this object.
  WarmUp(imager::Imager& imager, transcode::TranscodeService* service);
  WarmUp(const WarmUp&) = delete;
  WarmUp& operator=(const WarmUp&) = delete;
  WarmUp(WarmUp&&) = delete;
  WarmUp& operator=(WarmUp&&) = delete;
  ~WarmUp();

  /// Starts a run of `size` (Thumb or Preview) unless one is running; `out` receives the status either way.
  StartResult start(transcode::Preset size, Status& out);

  /// Cancels a running warm-up: stops listing and submitting, drops the queued warm jobs and waits for the running
  /// one (bounded by job_timeout_ms). No-op when nothing runs. Returns the status afterwards.
  Status cancel();

  /// Non-blocking cancel for the drain (the thread is joined by shutdown()).
  void requestStop();

  /// requestStop(), then joins the thread. False if it did not end by `deadline` (the destructor still joins).
  bool shutdown(std::chrono::steady_clock::time_point deadline);

  Status status() const;

private:
  void run(transcode::Preset size);
  void join();

  imager::Imager& m_imager;
  transcode::TranscodeService* m_service;

  std::mutex m_lifecycle; ///< serialises start / cancel / join of the thread
  std::thread m_thread;
  std::atomic<bool> m_cancel{false};
  std::atomic<uint64_t> m_scanned{0}, m_queued{0}, m_localSkipped{0};

  mutable std::mutex m_mutex; ///< guards the fields below
  std::condition_variable m_cv;
  Status m_status;
  uint64_t m_baseGenerated{0}, m_baseFailed{0}, m_baseSkipped{0}; ///< service counters when the run started
};

/// JSON of a status (see docs/user/API.md "Warm-up"): {"state":"disabled"} when disabled, otherwise all fields.
crow::json::wvalue warmJson(const WarmUp::Status& s);

} // namespace server
