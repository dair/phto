#include "WarmUp.h"

#include <crow.h>
#include <imager/Imager.h>
#include <transcode/Parse.h>
#include <transcode/Source.h>
#include <transcode/TranscodeService.h>

#include <string>
#include <utility>

namespace server {

namespace {

constexpr uint32_t PAGE_SIZE = 200;

int64_t nowEpoch() noexcept {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

const char* stateName(WarmUp::State s) noexcept {
  switch (s) {
    case WarmUp::State::Disabled:
      return "disabled";
    case WarmUp::State::Idle:
      return "idle";
    case WarmUp::State::Running:
      return "running";
    case WarmUp::State::Done:
      return "done";
    case WarmUp::State::Cancelled:
      return "cancelled";
    case WarmUp::State::Failed:
      return "failed";
  }
  return "failed";
}

} // namespace

WarmUp::WarmUp(imager::Imager& imager, transcode::TranscodeService* service)
  : m_imager(imager),
    m_service(service) {
  m_status.state = service == nullptr ? State::Disabled : State::Idle;
}

WarmUp::~WarmUp() {
  requestStop();
  std::lock_guard lock{m_lifecycle};
  join();
}

void WarmUp::join() {
  if (m_thread.joinable()) {
    m_thread.join();
  }
}

WarmUp::StartResult WarmUp::start(transcode::Preset size, Status& out) {
  if (m_service == nullptr) {
    out = status();
    return StartResult::Disabled;
  }
  std::lock_guard lifecycle{m_lifecycle};
  bool running = false;
  {
    std::lock_guard lock{m_mutex};
    running = m_status.state == State::Running;
  }
  if (running) {
    out = status();
    return StartResult::AlreadyRunning;
  }
  join(); // the previous run has ended (its state is not Running): this only reaps the thread
  const transcode::TranscodeMetrics base = m_service->snapshot();
  m_cancel.store(false, std::memory_order_release);
  m_scanned = m_queued = m_localSkipped = 0;
  {
    std::lock_guard lock{m_mutex};
    m_status = Status{};
    m_status.state = State::Running;
    m_status.size = size;
    m_status.startedAt = nowEpoch();
    m_baseGenerated = base.warmGenerated;
    m_baseFailed = base.warmFailed;
    m_baseSkipped = base.warmSkipped;
  }
  m_thread = std::thread{[this, size] { run(size); }};
  out = status();
  return StartResult::Started;
}

void WarmUp::run(transcode::Preset size) {
  bool listFailed = false;
  bool stopped = false;
  uint32_t offset = 0;
  while (!stopped && !m_cancel.load(std::memory_order_acquire)) {
    imager::Imager::ImageList page;
    try {
      page = m_imager.listImagesChecked(offset, PAGE_SIZE);
    } catch (const std::exception& e) {
      CROW_LOG_ERROR << "warm-up: listing threw: " << e.what();
      listFailed = true;
      break;
    }
    if (!page) {
      CROW_LOG_ERROR << "warm-up: listing failed (database error)";
      listFailed = true;
      break;
    }
    for (const auto& item : *page) {
      if (m_cancel.load(std::memory_order_acquire)) {
        stopped = true;
        break;
      }
      ++m_scanned;
      const auto source = transcode::sourceFormatFromExtension(item.ext);
      if (transcode::mediaKindOf(source) != transcode::MediaKind::Image) {
        ++m_localSkipped;
        continue;
      }
      std::optional<std::filesystem::path> path;
      try {
        path = m_imager.getImagePath(item.id);
      } catch (const std::exception& e) {
        CROW_LOG_ERROR << "warm-up: getImagePath threw: " << e.what();
      }
      if (!path) { // deleted since the page was read, or unreadable
        ++m_localSkipped;
        continue;
      }
      const auto r = m_service->enqueueWarm(item.id, *path, source, size, m_cancel);
      if (r == transcode::TranscodeService::WarmResult::Cancelled) {
        stopped = true;
        break;
      }
      if (r == transcode::TranscodeService::WarmResult::Queued) {
        ++m_queued;
      }
    }
    if (page->size() < PAGE_SIZE) {
      break;
    }
    offset += static_cast<uint32_t>(page->size());
  }
  m_service->waitWarmIdle();

  const transcode::TranscodeMetrics end = m_service->snapshot();
  std::lock_guard lock{m_mutex};
  m_status.scanned = m_scanned;
  m_status.queued = m_queued;
  m_status.generated = end.warmGenerated - m_baseGenerated;
  m_status.failed = end.warmFailed - m_baseFailed;
  m_status.skipped = m_localSkipped + (end.warmSkipped - m_baseSkipped);
  m_status.finishedAt = nowEpoch();
  m_status.state = stopped || m_cancel.load(std::memory_order_acquire) ? State::Cancelled
                   : listFailed                                        ? State::Failed
                                                                       : State::Done;
  m_cv.notify_all();
}

WarmUp::Status WarmUp::cancel() {
  if (m_service == nullptr) {
    return status();
  }
  std::lock_guard lifecycle{m_lifecycle};
  bool running = false;
  {
    std::lock_guard lock{m_mutex};
    running = m_status.state == State::Running;
  }
  if (running) {
    requestStop();
  }
  join(); // waits for the running warm job; a no-op when the thread was already reaped
  return status();
}

void WarmUp::requestStop() {
  if (m_service != nullptr) {
    m_cancel.store(true, std::memory_order_release);
    m_service->cancelWarm(); // wakes an enqueueWarm blocked on a full queue
  }
}

bool WarmUp::shutdown(std::chrono::steady_clock::time_point deadline) {
  requestStop();
  {
    std::unique_lock lock{m_mutex};
    if (!m_cv.wait_until(lock, deadline, [&] { return m_status.state != State::Running; })) {
      return false;
    }
  }
  std::lock_guard lifecycle{m_lifecycle};
  join();
  return true;
}

WarmUp::Status WarmUp::status() const {
  Status s;
  uint64_t baseGenerated = 0, baseFailed = 0, baseSkipped = 0;
  {
    std::lock_guard lock{m_mutex};
    s = m_status;
    baseGenerated = m_baseGenerated;
    baseFailed = m_baseFailed;
    baseSkipped = m_baseSkipped;
  }
  if (s.state == State::Running) { // live counters; a finished run froze its own
    const transcode::TranscodeMetrics now = m_service->snapshot();
    s.scanned = m_scanned;
    s.queued = m_queued;
    s.generated = now.warmGenerated - baseGenerated;
    s.failed = now.warmFailed - baseFailed;
    s.skipped = m_localSkipped + (now.warmSkipped - baseSkipped);
  }
  return s;
}

crow::json::wvalue warmJson(const WarmUp::Status& s) {
  crow::json::wvalue v;
  v["state"] = stateName(s.state);
  if (s.state == WarmUp::State::Disabled) {
    return v;
  }
  v["size"] = std::string{transcode::toString(s.size)};
  v["scanned"] = s.scanned;
  v["queued"] = s.queued;
  v["generated"] = s.generated;
  v["skipped"] = s.skipped;
  v["failed"] = s.failed;
  v["startedAt"] = s.startedAt ? crow::json::wvalue{*s.startedAt} : crow::json::wvalue{nullptr};
  v["finishedAt"] = s.finishedAt ? crow::json::wvalue{*s.finishedAt} : crow::json::wvalue{nullptr};
  return v;
}

} // namespace server
