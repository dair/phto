#include "FakeJobs.h"

#include <transcode/CodecException.h>

#include <functional>
#include <stdexcept>
#include <thread>

namespace svc_test {

using namespace transcode;

namespace {

std::string stemOf(const std::filesystem::path& p) {
  return p.stem().string();
}

unsigned seedOf(const std::string& stem) {
  return static_cast<unsigned>(std::hash<std::string>{}(stem) & 0xffff);
}

} // namespace

TranscodeService::PlanFn FakeJobs::planFn() {
  return [this](
           const std::filesystem::path& path,
           SourceFormat source,
           Preset preset,
           OutputFormat output,
           const PipelineLimits& limits
         ) {
    const std::string stem = stemOf(path);
    ++planCalls;
    {
      std::lock_guard lk{m_mutex};
      m_plans.push_back({stem, preset, output});
    }
    const JobMode m = modeFor(stem, preset, output);
    switch (m) {
      case JobMode::PlanOpenFailed:
        throw CodecException(CodecErrorCode::OpenFailed, "fake: cannot open " + path.string());
      case JobMode::PlanCorrupt:
        throw CodecException(CodecErrorCode::Corrupt, "fake: corrupt source");
      case JobMode::PlanUnsupported:
        throw CodecException(CodecErrorCode::Unsupported, "fake: unsupported source");
      case JobMode::PlanTooLarge:
        throw CodecException(CodecErrorCode::TooLarge, "fake: over the pixel cap");
      default:
        break;
    }
    RenditionPlan plan;
    plan.path = path;
    plan.source = source;
    plan.preset = preset;
    plan.output = output;
    plan.limits = limits;
    plan.estimateBytes = estimate ? estimate(stem) : 1000;
    return plan;
  };
}

TranscodeService::RunFn FakeJobs::runFn() {
  return [this](const RenditionPlan& plan, const Resampler::CancelCheck& cancel) {
    const std::string stem = stemOf(plan.path);
    ++runStarted;
    const unsigned now = ++running;
    unsigned seen = maxRunning.load();
    while (now > seen && !maxRunning.compare_exchange_weak(seen, now)) {}
    {
      std::lock_guard lk{m_mutex};
      m_order.push_back(stem);
    }
    struct Done {
      FakeJobs& j;

      ~Done() {
        --j.running;
        ++j.runFinished;
      }
    } done{*this};
    while (blocked(stem)) {
      if (cancel && cancel()) {
        ++cancelSeen;
        RenditionResult r;
        r.status = RenditionStatus::Cancelled;
        return r;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    const JobMode m = modeFor(stem, plan.preset, plan.output);
    switch (m) {
      case JobMode::RunCorrupt:
        throw CodecException(CodecErrorCode::Corrupt, "fake: corrupt during decode");
      case JobMode::RunOutOfMemory:
        throw CodecException(CodecErrorCode::OutOfMemory, "fake: out of memory");
      case JobMode::RunEncodeFailed:
        throw CodecException(CodecErrorCode::EncodeFailed, "fake: encoder failed");
      case JobMode::RunRuntimeError:
        throw std::runtime_error("fake: unexpected failure");
      default:
        break;
    }
    RenditionResult r;
    r.status = RenditionStatus::Ok;
    r.bytes = expectedBytes(stem);
    r.format = plan.output;
    r.width = 10;
    r.height = 10;
    return r;
  };
}

JobMode FakeJobs::modeFor(const std::string& stem, Preset p, OutputFormat f) const {
  if (modeFull) {
    return modeFull(stem, p, f);
  }
  return mode ? mode(stem, p) : JobMode::Ok;
}

Bytes FakeJobs::expectedBytes(const std::string& stem) const {
  return patternBytes(outputBytes, seedOf(stem));
}

bool FakeJobs::blocked(const std::string& stem) const {
  std::lock_guard lk{m_mutex};
  return m_holdAll || m_held.count(stem) > 0;
}

void FakeJobs::holdAll() {
  std::lock_guard lk{m_mutex};
  m_holdAll = true;
}

void FakeJobs::releaseAll() {
  std::lock_guard lk{m_mutex};
  m_holdAll = false;
  m_held.clear();
}

void FakeJobs::hold(const std::string& stem) {
  std::lock_guard lk{m_mutex};
  m_held.insert(stem);
}

void FakeJobs::release(const std::string& stem) {
  std::lock_guard lk{m_mutex};
  m_held.erase(stem);
}

bool FakeJobs::waitStarted(unsigned n, int timeoutMs) const {
  return waitUntil([&] { return runStarted.load() >= n; }, timeoutMs);
}

std::vector<FakeJobs::PlanRecord> FakeJobs::plans() const {
  std::lock_guard lk{m_mutex};
  return m_plans;
}

std::vector<std::string> FakeJobs::startOrder() const {
  std::lock_guard lk{m_mutex};
  return m_order;
}

} // namespace svc_test
