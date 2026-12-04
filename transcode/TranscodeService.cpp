#include "TranscodeService.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Admission.h"
#include "CodecException.h"
#include "DerivativeCache.h"
#include "NegativeCache.h"
#include "Pipeline.h"
#include "types/DerivativeKey.h"

namespace transcode {

namespace {

constexpr auto EAGER_RETRY = std::chrono::milliseconds{25};

/// One in-progress generation (plan 0023 §7.5): the leader fills `result`, followers wait for `done`.
struct Flight {
  std::mutex mutex;
  std::condition_variable cv;
  bool done{false};
  TranscodeResult result;
};

/// A queued background job: an upload-triggered thumbnail (`warm` false) or a library warm-up job.
struct EagerJob {
  std::string id;
  std::filesystem::path path;
  SourceFormat source{SourceFormat::Unknown};
  Preset preset{Preset::Thumb};
  bool warm{false};
  uint64_t epoch{0}; ///< warm jobs: the cancelWarm() generation they were queued in
};

/// What the worker did with a job; counted per origin.
enum class Outcome : size_t {
  Generated,
  Failed,
  Skipped,
  Dropped,
};
constexpr size_t OUTCOME_COUNT = 4;

OutputFormat defaultFormat(SourceFormat source) noexcept {
  return source == SourceFormat::Png ? OutputFormat::Png : OutputFormat::Jpeg;
}

bool isImage(SourceFormat f) noexcept {
  return f == SourceFormat::Jpeg || f == SourceFormat::Png || f == SourceFormat::Heic || f == SourceFormat::Nef;
}

TranscodeResult makeResult(TranscodeStatus status, std::string message = {}) {
  TranscodeResult r;
  r.status = status;
  r.message = std::move(message);
  return r;
}

RequestResult requestResult(TranscodeStatus s) noexcept {
  switch (s) {
    case TranscodeStatus::Hit:
      return RequestResult::Hit;
    case TranscodeStatus::Generated:
      return RequestResult::Miss;
    case TranscodeStatus::TooLarge:
      return RequestResult::TooLarge;
    case TranscodeStatus::Failed:
      return RequestResult::Failed;
    case TranscodeStatus::Busy:
    case TranscodeStatus::ShuttingDown:
    case TranscodeStatus::InvalidArgument:
      break;
  }
  return RequestResult::Busy;
}

} // namespace

struct TranscodeService::Impl {
  explicit Impl(Options o)
    : options(std::move(o)),
      limits{options.maxSourcePixels, static_cast<size_t>(options.maxMemoryBytes)},
      cache(
        DerivativeCache::Options{
          options.cacheDir, options.cacheMaxBytes, options.now, options.sweepInterval, {}, {}, {}
        }
      ),
      admission(Admission::Options{options.maxConcurrent, options.maxMemoryBytes, options.maxWaiting}),
      negative(options.negativeCapacity, options.negativeTtl, options.now) {
    if (!options.plan) {
      options.plan = [](
                       const std::filesystem::path& path,
                       SourceFormat source,
                       Preset preset,
                       OutputFormat output,
                       const PipelineLimits& lim
                     ) {
        return planRendition(path, source, preset, output, lim);
      };
    }
    if (!options.run) {
      options.run = [](const RenditionPlan& plan, const Resampler::CancelCheck& cancel) {
        return runRendition(plan, cancel);
      };
    }
  }

  Options options;
  PipelineLimits limits;
  DerivativeCache cache;
  Admission admission;
  NegativeCache negative;

  /// beginShutdown(): no new generation, admission waiters and eager jobs are cancelled; running interactive jobs
  /// are NOT (the drain lets them finish).
  std::atomic<bool> shuttingDown{false};
  /// shutdown(): the hard backstop that also cancels running interactive jobs.
  std::atomic<bool> hardCancel{false};
  std::array<std::array<std::atomic<uint64_t>, REQUEST_RESULT_COUNT>, 3> requests{};
  std::atomic<uint64_t> jobs{0};
  std::atomic<uint64_t> wideGamut{0};
  std::atomic<uint64_t> eagerQueued{0};
  std::atomic<uint64_t> eagerDropped{0};
  std::atomic<uint64_t> warmQueued{0};
  std::array<std::array<std::atomic<uint64_t>, OUTCOME_COUNT>, 2> outcomes{}; ///< [warm][Outcome]

  std::mutex flightsMutex;
  std::unordered_map<DerivativeKey, std::shared_ptr<Flight>, DerivativeKeyHash> flights;

  std::mutex eagerMutex;
  std::condition_variable eagerCv;
  std::deque<EagerJob> eagerQueue;
  bool eagerStop{false};
  bool eagerBusy{false};
  bool eagerDone{false};
  size_t warmPending{0}; ///< warm jobs queued or running (guarded by eagerMutex)
  uint64_t warmEpoch{0}; ///< bumped by cancelWarm(); warm jobs of an older epoch are dropped (guarded by eagerMutex)
  std::thread eagerThread;

  void count(Preset p, RequestResult r) noexcept {
    requests[static_cast<size_t>(p)][static_cast<size_t>(r)].fetch_add(1, std::memory_order_relaxed);
  }

  /// Maps a failure to a result and remembers it unless it may be transient (OpenFailed: the source can come back).
  TranscodeResult failure(const DerivativeKey& key, const std::exception& e) {
    TranscodeStatus status = TranscodeStatus::Failed;
    bool remember = true;
    if (const auto* ce = dynamic_cast<const CodecException*>(&e)) {
      if (ce->code() == CodecErrorCode::TooLarge) {
        status = TranscodeStatus::TooLarge;
      } else if (ce->code() == CodecErrorCode::OpenFailed) {
        remember = false;
      }
    }
    if (remember) {
      negative.put(key, status, e.what());
    }
    return makeResult(status, e.what());
  }

  std::optional<TranscodeResult> cached(const DerivativeKey& key) {
    if (auto p = cache.lookup(key.id, key.preset, key.format)) {
      TranscodeResult r = makeResult(TranscodeStatus::Hit);
      r.path = std::move(*p);
      return r;
    }
    if (auto n = negative.get(key)) {
      return makeResult(n->status, std::move(n->message));
    }
    return std::nullopt;
  }

  /// True when a job of the given kind must stop: eager jobs on beginShutdown(), interactive ones only on shutdown().
  bool stopRequested(bool eager) const noexcept {
    return (eager ? shuttingDown : hardCancel).load(std::memory_order_acquire);
  }

  /// Runs the rendition under `ticket` (released as soon as the pixels are encoded), publishes, never throws.
  TranscodeResult runJob(const DerivativeKey& key, const RenditionPlan& plan, Admission::Ticket ticket, bool eager) {
    jobs.fetch_add(1, std::memory_order_relaxed);
    const auto start = Clock::now();
    const auto cancel = [this, start, eager] {
      return stopRequested(eager) || Clock::now() - start >= options.jobTimeout;
    };
    RenditionResult rendered;
    try {
      rendered = options.run(plan, cancel);
    } catch (const std::exception& e) {
      return failure(key, e);
    }
    ticket.release();
    if (rendered.status == RenditionStatus::Cancelled) {
      if (stopRequested(eager)) {
        return makeResult(TranscodeStatus::ShuttingDown, "cancelled by shutdown");
      }
      const std::string msg = "transcode job timed out after " + std::to_string(options.jobTimeout.count()) + " ms";
      negative.put(key, TranscodeStatus::Failed, msg);
      return makeResult(TranscodeStatus::Failed, msg);
    }
    if (rendered.wideGamutUntagged) {
      wideGamut.fetch_add(1, std::memory_order_relaxed);
    }
    TranscodeResult r = makeResult(TranscodeStatus::Generated);
    try {
      if (cache.publish(key.id, key.preset, key.format, rendered.bytes)) {
        r.path = cache.pathFor(key.id, key.preset, key.format);
        return r;
      }
    } catch (const std::exception& e) {
      return failure(key, e);
    }
    r.bytes = std::make_shared<const std::vector<uint8_t>>(std::move(rendered.bytes));
    return r;
  }

  /// Interactive leader: plan, acquire (waiting up to `deadline`), run.
  TranscodeResult lead(
    const DerivativeKey& key, const std::filesystem::path& path, SourceFormat source, Clock::time_point deadline
  ) {
    try {
      if (auto c = cached(key)) { // a previous flight may have finished between our miss and our registration
        return std::move(*c);
      }
      const RenditionPlan plan = options.plan(path, source, key.preset, key.format, limits);
      Admission::Outcome out = admission.acquire(plan.estimateBytes, deadline);
      switch (out.status) {
        case AdmissionStatus::Ok:
          return runJob(key, plan, std::move(out.ticket), false);
        case AdmissionStatus::TooLarge:
          negative.put(key, TranscodeStatus::TooLarge, "estimate exceeds the memory budget");
          return makeResult(TranscodeStatus::TooLarge, "estimate exceeds the memory budget");
        case AdmissionStatus::ShuttingDown:
          return makeResult(TranscodeStatus::ShuttingDown);
        case AdmissionStatus::Busy:
          break;
      }
      return makeResult(TranscodeStatus::Busy, "transcode queue full or wait expired");
    } catch (const std::exception& e) {
      return failure(key, e);
    }
  }

  /// Publishes the outcome to the flight's followers and removes the flight.
  void finish(const DerivativeKey& key, const std::shared_ptr<Flight>& flight, const TranscodeResult& result) {
    {
      std::lock_guard lock{flightsMutex};
      flights.erase(key);
    }
    {
      std::lock_guard lock{flight->mutex};
      flight->result = result;
      flight->done = true;
    }
    flight->cv.notify_all();
  }

  TranscodeResult follow(const std::shared_ptr<Flight>& flight, Clock::time_point deadline) {
    std::unique_lock lock{flight->mutex};
    if (!flight->cv.wait_until(lock, deadline, [&] { return flight->done; })) {
      return makeResult(TranscodeStatus::Busy, "timed out waiting for the running transcode");
    }
    return flight->result;
  }

  // ---- eager thumbnails ----

  bool warmCancelled(const EagerJob& job) {
    std::lock_guard lock{eagerMutex};
    return job.warm && job.epoch != warmEpoch;
  }

  Outcome eagerProcess(const EagerJob& job) {
    const DerivativeKey key{job.id, job.preset, defaultFormat(job.source)};
    try {
      if (cached(key)) {
        return Outcome::Skipped;
      }
      const RenditionPlan plan = options.plan(job.path, job.source, key.preset, key.format, limits);
      Admission::Ticket ticket;
      while (true) {
        Admission::Outcome out = admission.tryAcquire(plan.estimateBytes);
        if (out.status == AdmissionStatus::Ok) {
          ticket = std::move(out.ticket);
          break;
        }
        if (out.status == AdmissionStatus::TooLarge) {
          negative.put(key, TranscodeStatus::TooLarge, "estimate exceeds the memory budget");
          return Outcome::Failed;
        }
        if (out.status == AdmissionStatus::ShuttingDown) {
          return Outcome::Dropped;
        }
        std::unique_lock lock{eagerMutex}; // Busy: an interactive request has priority; retry shortly
        if (eagerCv.wait_for(lock, EAGER_RETRY, [&] { return eagerStop || (job.warm && job.epoch != warmEpoch); })) {
          return Outcome::Dropped;
        }
      }
      if (warmCancelled(job)) {
        return Outcome::Dropped;
      }
      auto flight = std::make_shared<Flight>();
      {
        std::lock_guard lock{flightsMutex};
        if (!flights.try_emplace(key, flight).second) {
          return Outcome::Skipped; // an interactive request is already generating this key
        }
      }
      if (auto c = cached(key)) { // published or failed between our first check and the registration
        finish(key, flight, *c);
        return Outcome::Skipped;
      }
      const TranscodeResult r = runJob(key, plan, std::move(ticket), true);
      finish(key, flight, r);
      switch (r.status) {
        case TranscodeStatus::Generated:
          return Outcome::Generated;
        case TranscodeStatus::ShuttingDown:
          return Outcome::Dropped;
        default:
          return Outcome::Failed;
      }
    } catch (const std::exception& e) {
      (void)failure(key, e);
      return Outcome::Failed;
    }
  }

  void eagerRun() {
    std::unique_lock lock{eagerMutex};
    while (true) {
      eagerCv.wait(lock, [&] { return eagerStop || !eagerQueue.empty(); });
      if (eagerStop) {
        break;
      }
      EagerJob job = std::move(eagerQueue.front());
      eagerQueue.pop_front();
      eagerBusy = true;
      eagerCv.notify_all(); // room for a blocked enqueueWarm
      lock.unlock();
      const Outcome outcome = eagerProcess(job);
      outcomes[job.warm][static_cast<size_t>(outcome)].fetch_add(1, std::memory_order_relaxed);
      lock.lock();
      eagerBusy = false;
      if (job.warm) {
        --warmPending;
      }
      eagerCv.notify_all();
    }
    eagerDone = true;
    eagerCv.notify_all();
  }
};

TranscodeService::TranscodeService(Options options)
  : m_impl(std::make_unique<Impl>(std::move(options))) {
  m_impl->eagerThread = std::thread{[this] { m_impl->eagerRun(); }}; // also serves the warm-up
}

TranscodeService::~TranscodeService() {
  if (m_impl) {
    beginShutdown();
    if (m_impl->eagerThread.joinable()) {
      m_impl->eagerThread.join();
    }
  }
}

TranscodeResult TranscodeService::get(
  std::string_view id,
  const std::filesystem::path& sourcePath,
  SourceFormat source,
  const Rendition& rendition,
  Clock::time_point deadline
) {
  Impl& s = *m_impl;
  if (!DerivativeCache::validId(id) || !rendition.isDerivative()) {
    return makeResult(TranscodeStatus::InvalidArgument, "bad id or rendition");
  }
  const DerivativeKey key{std::string{id}, rendition.preset, rendition.format};
  const auto counted = [&](TranscodeResult r) {
    s.count(key.preset, requestResult(r.status));
    return r;
  };
  if (auto p = s.cache.lookup(key.id, key.preset, key.format)) {
    TranscodeResult r = makeResult(TranscodeStatus::Hit);
    r.path = std::move(*p);
    return counted(std::move(r));
  }
  if (s.shuttingDown.load(std::memory_order_acquire)) {
    return counted(makeResult(TranscodeStatus::ShuttingDown));
  }
  if (auto n = s.negative.get(key)) {
    return counted(makeResult(n->status, std::move(n->message)));
  }

  std::shared_ptr<Flight> flight;
  bool leader = false;
  {
    std::lock_guard lock{s.flightsMutex};
    auto [it, inserted] = s.flights.try_emplace(key);
    if (inserted) {
      it->second = std::make_shared<Flight>();
    }
    flight = it->second;
    leader = inserted;
  }
  if (!leader) {
    return counted(s.follow(flight, deadline));
  }
  TranscodeResult result = s.lead(key, sourcePath, source, deadline);
  s.finish(key, flight, result);
  return counted(std::move(result));
}

bool TranscodeService::enqueueEager(std::string_view id, const std::filesystem::path& sourcePath, SourceFormat source) {
  Impl& s = *m_impl;
  if (!s.options.eagerThumbnails || !DerivativeCache::validId(id) || !isImage(source)) {
    return false;
  }
  {
    std::lock_guard lock{s.eagerMutex};
    if (s.eagerStop || s.eagerQueue.size() >= s.options.eagerQueueCapacity) {
      s.eagerDropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    s.eagerQueue.push_back({std::string{id}, sourcePath, source, Preset::Thumb, false, 0});
    s.eagerQueued.fetch_add(1, std::memory_order_relaxed);
  }
  s.eagerCv.notify_all();
  return true;
}

TranscodeService::WarmResult TranscodeService::enqueueWarm(
  std::string_view id,
  const std::filesystem::path& sourcePath,
  SourceFormat source,
  Preset preset,
  const std::atomic<bool>& cancel
) {
  Impl& s = *m_impl;
  const DerivativeKey key{std::string{id}, preset, defaultFormat(source)};
  if (!DerivativeCache::validId(id) || preset == Preset::Full || !isImage(source) || s.cached(key)) {
    s.outcomes[1][static_cast<size_t>(Outcome::Skipped)].fetch_add(1, std::memory_order_relaxed);
    return WarmResult::Skipped;
  }
  const size_t limit = std::max<size_t>(1, s.options.eagerQueueCapacity / 2);
  {
    std::unique_lock lock{s.eagerMutex};
    s.eagerCv.wait(lock, [&] {
      return s.eagerStop || cancel.load(std::memory_order_acquire) || s.eagerQueue.size() < limit;
    });
    if (s.eagerStop || cancel.load(std::memory_order_acquire)) {
      return WarmResult::Cancelled;
    }
    s.eagerQueue.push_back({std::string{id}, sourcePath, source, preset, true, s.warmEpoch});
    ++s.warmPending;
    s.warmQueued.fetch_add(1, std::memory_order_relaxed);
  }
  s.eagerCv.notify_all();
  return WarmResult::Queued;
}

void TranscodeService::cancelWarm() {
  Impl& s = *m_impl;
  {
    std::lock_guard lock{s.eagerMutex};
    ++s.warmEpoch;
    const size_t before = s.eagerQueue.size();
    std::erase_if(s.eagerQueue, [](const EagerJob& j) { return j.warm; });
    const size_t dropped = before - s.eagerQueue.size();
    s.warmPending -= dropped;
    s.outcomes[1][static_cast<size_t>(Outcome::Dropped)].fetch_add(dropped, std::memory_order_relaxed);
  }
  s.eagerCv.notify_all();
}

void TranscodeService::waitWarmIdle() {
  Impl& s = *m_impl;
  std::unique_lock lock{s.eagerMutex};
  s.eagerCv.wait(lock, [&] { return s.warmPending == 0; });
}

void TranscodeService::purge(std::string_view id) {
  m_impl->cache.purge(id);
  m_impl->negative.eraseId(id);
}

void TranscodeService::note(Preset size, RequestResult result) noexcept {
  m_impl->count(size, result);
}

TranscodeMetrics TranscodeService::snapshot() const {
  const Impl& s = *m_impl;
  TranscodeMetrics m;
  for (size_t p = 0; p < m.requests.size(); ++p) {
    for (size_t r = 0; r < REQUEST_RESULT_COUNT; ++r) {
      m.requests[p][r] = s.requests[p][r].load(std::memory_order_relaxed);
    }
  }
  const CacheStats c = s.cache.stats();
  m.jobsRun = s.jobs.load(std::memory_order_relaxed);
  m.untaggedWideGamut = s.wideGamut.load(std::memory_order_relaxed);
  m.evictions = c.evictions;
  m.writeFailures = c.writeFailures;
  m.eagerQueued = s.eagerQueued.load(std::memory_order_relaxed);
  m.eagerDropped = s.eagerDropped.load(std::memory_order_relaxed);
  const auto outcome = [&s](bool warm, Outcome o) {
    return s.outcomes[warm][static_cast<size_t>(o)].load(std::memory_order_relaxed);
  };
  m.eagerGenerated = outcome(false, Outcome::Generated);
  m.eagerFailed = outcome(false, Outcome::Failed);
  m.eagerSkipped = outcome(false, Outcome::Skipped);
  m.warmQueued = s.warmQueued.load(std::memory_order_relaxed);
  m.warmGenerated = outcome(true, Outcome::Generated);
  m.warmFailed = outcome(true, Outcome::Failed);
  m.warmSkipped = outcome(true, Outcome::Skipped);
  m.warmDropped = outcome(true, Outcome::Dropped);
  m.running = s.admission.running();
  m.waiting = s.admission.waiting();
  m.reservedBytes = s.admission.reservedBytes();
  m.cacheBytes = c.bytes;
  m.cacheFiles = c.files;
  m.negativeEntries = s.negative.size();
  return m;
}

void TranscodeService::beginShutdown() {
  Impl& s = *m_impl;
  s.shuttingDown.store(true, std::memory_order_release);
  s.admission.beginShutdown();
  {
    std::lock_guard lock{s.eagerMutex};
    s.eagerStop = true;
    const auto warmJobs =
      static_cast<size_t>(std::ranges::count_if(s.eagerQueue, [](const EagerJob& j) { return j.warm; }));
    s.eagerDropped.fetch_add(s.eagerQueue.size() - warmJobs, std::memory_order_relaxed);
    s.outcomes[1][static_cast<size_t>(Outcome::Dropped)].fetch_add(warmJobs, std::memory_order_relaxed);
    s.warmPending -= warmJobs;
    s.eagerQueue.clear();
  }
  s.eagerCv.notify_all();
}

bool TranscodeService::shutdown(Clock::time_point deadline) {
  Impl& s = *m_impl;
  beginShutdown();
  s.hardCancel.store(true, std::memory_order_release); // backstop: normally the drain left nothing running
  {
    std::unique_lock lock{s.eagerMutex};
    if (!s.eagerCv.wait_until(lock, deadline, [&] { return s.eagerDone; })) {
      return false;
    }
  }
  if (s.eagerThread.joinable()) {
    s.eagerThread.join();
  }
  return s.cache.stop(deadline);
}

bool TranscodeService::waitIdle(Clock::time_point deadline) {
  Impl& s = *m_impl;
  {
    std::unique_lock lock{s.eagerMutex};
    if (!s.eagerCv.wait_until(lock, deadline, [&] { return s.eagerStop || (s.eagerQueue.empty() && !s.eagerBusy); })) {
      return false;
    }
  }
  return s.cache.waitIdle(deadline);
}

} // namespace transcode
