#include "Admission.h"

#include <algorithm>
#include <utility>

namespace transcode {

Admission::Ticket::Ticket(Ticket&& other) noexcept
  : m_owner(std::exchange(other.m_owner, nullptr)),
    m_bytes(std::exchange(other.m_bytes, 0)) {}

Admission::Ticket& Admission::Ticket::operator=(Ticket&& other) noexcept {
  if (this != &other) {
    release();
    m_owner = std::exchange(other.m_owner, nullptr);
    m_bytes = std::exchange(other.m_bytes, 0);
  }
  return *this;
}

Admission::Ticket::~Ticket() {
  release();
}

void Admission::Ticket::release() noexcept {
  if (m_owner != nullptr) {
    std::exchange(m_owner, nullptr)->release(m_bytes);
    m_bytes = 0;
  }
}

Admission::Admission(const Options& options)
  : m_options(options) {}

bool Admission::canGrant(uint64_t bytes) const noexcept {
  return m_running < m_options.slots && m_reserved + bytes <= m_options.memoryBytes;
}

Admission::Outcome Admission::grant(uint64_t bytes) {
  ++m_running;
  m_reserved += bytes;
  return {AdmissionStatus::Ok, Ticket{this, bytes}};
}

Admission::Outcome Admission::acquire(uint64_t bytes, Clock::time_point deadline) {
  std::unique_lock lock{m_mutex};
  if (m_shutdown) {
    return {AdmissionStatus::ShuttingDown, {}};
  }
  if (bytes > m_options.memoryBytes) {
    return {AdmissionStatus::TooLarge, {}};
  }
  if (m_queue.empty() && canGrant(bytes)) {
    return grant(bytes);
  }
  if (m_queue.size() >= m_options.maxWaiting) {
    return {AdmissionStatus::Busy, {}};
  }
  const uint64_t seq = m_nextSeq++;
  m_queue.push_back(seq);
  const bool signalled =
    m_cv.wait_until(lock, deadline, [&] { return m_shutdown || (m_queue.front() == seq && canGrant(bytes)); });
  if (signalled && !m_shutdown) {
    m_queue.pop_front();
    Outcome out = grant(bytes);
    m_cv.notify_all(); // the next waiter may fit too
    return out;
  }
  m_queue.erase(std::find(m_queue.begin(), m_queue.end(), seq));
  m_cv.notify_all(); // a new head may be grantable
  return {m_shutdown ? AdmissionStatus::ShuttingDown : AdmissionStatus::Busy, {}};
}

Admission::Outcome Admission::tryAcquire(uint64_t bytes) {
  std::lock_guard lock{m_mutex};
  if (m_shutdown) {
    return {AdmissionStatus::ShuttingDown, {}};
  }
  if (bytes > m_options.memoryBytes) {
    return {AdmissionStatus::TooLarge, {}};
  }
  if (!m_queue.empty() || !canGrant(bytes)) {
    return {AdmissionStatus::Busy, {}};
  }
  return grant(bytes);
}

void Admission::beginShutdown() {
  {
    std::lock_guard lock{m_mutex};
    m_shutdown = true;
  }
  m_cv.notify_all();
}

void Admission::release(uint64_t bytes) noexcept {
  {
    std::lock_guard lock{m_mutex};
    --m_running;
    m_reserved -= bytes;
  }
  m_cv.notify_all();
}

uint64_t Admission::running() const {
  std::lock_guard lock{m_mutex};
  return m_running;
}

uint64_t Admission::waiting() const {
  std::lock_guard lock{m_mutex};
  return m_queue.size();
}

uint64_t Admission::reservedBytes() const {
  std::lock_guard lock{m_mutex};
  return m_reserved;
}

} // namespace transcode
