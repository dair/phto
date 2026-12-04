#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>

#include "Resampler.h"
#include "types/NowFn.h"
#include "types/PipelineLimits.h"
#include "types/Rendition.h"
#include "types/RenditionPlan.h"
#include "types/RenditionResult.h"
#include "types/RequestResult.h"
#include "types/SourceFormat.h"
#include "types/TranscodeMetrics.h"
#include "types/TranscodeResult.h"

namespace transcode {

/// Facade of the rendition subsystem (plan 0023 §7.5, §8): derivative cache, single-flight, admission, negative
/// cache, eager thumbnails, metrics, shutdown. Independent of Crow and libimager: the caller resolves the source
/// path and format. Thread-safe; destroy only after every get() call has returned.
class TranscodeService {
public:
  using Clock = std::chrono::steady_clock;
  /// Test seams; empty = planRendition / runRendition.
  using PlanFn = std::function<RenditionPlan(
    const std::filesystem::path& path,
    SourceFormat source,
    Preset preset,
    OutputFormat output,
    const PipelineLimits& limits
  )>;
  using RunFn = std::function<RenditionResult(const RenditionPlan& plan, const Resampler::CancelCheck& cancel)>;

  struct Options {
    std::filesystem::path cacheDir{};              ///< `cache_dir`
    uint64_t cacheMaxBytes{uint64_t{20480} << 20}; ///< `cache_max_mb`
    uint32_t maxConcurrent{2};                     ///< `max_concurrent`
    uint32_t maxWaiting{4};                        ///< `max_waiting`
    uint64_t maxMemoryBytes{uint64_t{1024} << 20}; ///< `max_memory_mb`
    uint64_t maxSourcePixels{100'000'000};         ///< `max_source_megapixels`
    std::chrono::milliseconds jobTimeout{30000};   ///< `job_timeout_ms`
    bool eagerThumbnails{true}; ///< `eager_thumbnails` (false: enqueueEager = false; warm-up still works)
    size_t eagerQueueCapacity{256};
    size_t negativeCapacity{4096};
    std::chrono::milliseconds negativeTtl{std::chrono::minutes{10}};
    std::chrono::milliseconds sweepInterval{std::chrono::minutes{10}}; ///< cache eviction walk period
    NowFn now{}; ///< wall clock of the negative cache and the cache; empty = system
    PlanFn plan{};
    RunFn run{};
  };

  /// Creates the cache directories and starts the cache and (if enabled) eager threads. Throws std::runtime_error
  /// if the cache directory cannot be prepared.
  explicit TranscodeService(Options options);
  TranscodeService(const TranscodeService&) = delete;
  TranscodeService& operator=(const TranscodeService&) = delete;
  ~TranscodeService();

  /// Returns the derivative `rendition` (kind Derivative) of the stored image `id`:
  ///  1. invalid id / non-Derivative rendition: InvalidArgument;
  ///  2. cache hit: Hit, without touching Admission;
  ///  3. shutting down: ShuttingDown;
  ///  4. negative-cached key: the remembered Failed/TooLarge;
  ///  5. single-flight: one leader plans, acquires Admission(estimate, deadline), runs, publishes; followers wait
  ///     for the flight until their own `deadline` (then Busy) and never cancel the leader.
  /// Generated carries the cache path, or the encoded bytes if publishing failed. Busy = admission full or wait
  /// expired. The request counters of §10 are updated here (hit/miss/busy/too_large/failed).
  TranscodeResult get(
    std::string_view id,
    const std::filesystem::path& sourcePath,
    SourceFormat source,
    const Rendition& rendition,
    Clock::time_point deadline
  );

  /// Queues generation of the `thumb` preset (PNG for PNG sources, JPEG otherwise) for a new image. Returns true
  /// if queued; false (counted as dropped when due to overflow/shutdown) otherwise, also for an invalid id or a
  /// non-image source. A queue of `eagerQueueCapacity` drops on overflow; one worker uses Admission::tryAcquire
  /// and skips keys that are cached or negative-cached.
  bool enqueueEager(std::string_view id, const std::filesystem::path& sourcePath, SourceFormat source);

  enum class WarmResult {
    Queued,    ///< a job was queued
    Skipped,   ///< nothing to do: bad id, preset Full, not an image, or the rendition is cached / negative-cached
    Cancelled, ///< `cancel` was set or the service is shutting down
  };

  /// Library warm-up (plan 0023 §16.4): queues generation of `preset` (Thumb or Preview; PNG for PNG sources, JPEG
  /// otherwise) of an existing image. Unlike enqueueEager it never drops: it BLOCKS while the queue holds at least
  /// max(1, eagerQueueCapacity / 2) entries (the other half stays free for uploads) and returns Cancelled as soon as
  /// `cancel` is true (call cancelWarm() after setting it, to wake the waiter) or the service shuts down. Warm jobs
  /// run through the same worker and Admission::tryAcquire as eager ones, so requests keep priority. Works also with
  /// `eagerThumbnails = false`. `cancel` must outlive the call.
  WarmResult enqueueWarm(
    std::string_view id,
    const std::filesystem::path& sourcePath,
    SourceFormat source,
    Preset preset,
    const std::atomic<bool>& cancel
  );

  /// Drops the queued warm jobs (upload jobs stay) and wakes blocked enqueueWarm callers. A running warm job
  /// finishes. Idempotent.
  void cancelWarm();

  /// Blocks until no warm job is queued or running (also after cancelWarm / beginShutdown, once the running one ends).
  void waitWarmIdle();

  /// Unlinks the cache files of `id` and clears its negative-cache entries. Idempotent.
  void purge(std::string_view id);

  /// Counts a request outcome decided by the route (original, not_modified, unsupported, ...).
  void note(Preset size, RequestResult result) noexcept;

  TranscodeMetrics snapshot() const;

  /// Starts the drain: new get() calls that would need to generate answer ShuttingDown (cache hits are still
  /// served), every Admission waiter is woken with ShuttingDown, the eager and warm queues are dropped, blocked
  /// enqueueWarm calls return Cancelled and a running EAGER/warm job is cancelled. Running interactive jobs (a get()
  /// that already holds a ticket) are NOT cancelled: they finish and publish, so a draining server completes the
  /// requests it started. Idempotent; call at the start of the drain.
  void beginShutdown();

  /// beginShutdown(), then the hard backstop: running interactive jobs are cancelled too (their get() returns
  /// ShuttingDown), then joins the eager and cache threads. True when all were joined by `deadline`. Callers have
  /// normally drained their requests before this.
  bool shutdown(Clock::time_point deadline);

  /// Test synchronisation: waits until the cache's startup work/eviction and the eager queue are idle.
  bool waitIdle(Clock::time_point deadline);

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

} // namespace transcode
