#pragma once

// Helpers for the Admission tests (plan 0023 step 6): an acquire() running on its own thread with recorded outcome.

#include <transcode/Admission.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "SvcUtil.h"

namespace svc_test {

using transcode::Admission;
using transcode::AdmissionStatus;

inline Admission::Options admissionOptions(std::uint32_t slots, std::uint64_t memory, std::uint32_t maxWaiting) {
  Admission::Options o;
  o.slots = slots;
  o.memoryBytes = memory;
  o.maxWaiting = maxWaiting;
  return o;
}

/// Runs `Admission::acquire` on a thread. On return it records the status and the global grant order, then either
/// releases the ticket at once (holdTicket = false) or keeps it until release()/destruction.
class AsyncAcquire {
public:
  AsyncAcquire(
    Admission& adm,
    std::uint64_t bytes,
    std::chrono::milliseconds timeout,
    std::atomic<int>& sequence,
    bool holdTicket = false
  )
    : m_thread([this, &adm, bytes, timeout, &sequence, holdTicket] {
        const auto begin = std::chrono::steady_clock::now();
        auto out = adm.acquire(bytes, begin + timeout);
        m_elapsed = std::chrono::steady_clock::now() - begin;
        m_order = sequence.fetch_add(1);
        m_status = out.status;
        m_done = true;
        if (holdTicket) {
          while (!m_release.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
          }
        }
      }) {}

  ~AsyncAcquire() {
    release();
    join();
  }

  AsyncAcquire(const AsyncAcquire&) = delete;
  AsyncAcquire& operator=(const AsyncAcquire&) = delete;

  bool done() const {
    return m_done.load();
  }

  void release() {
    m_release = true;
  }

  void join() {
    if (m_thread.joinable()) {
      m_thread.join();
    }
  }

  AdmissionStatus status() const {
    return m_status;
  }

  int order() const {
    return m_order;
  }

  std::chrono::milliseconds elapsed() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(m_elapsed);
  }

private:
  std::atomic<bool> m_done{false};
  std::atomic<bool> m_release{false};
  AdmissionStatus m_status{AdmissionStatus::Busy};
  int m_order{-1};
  std::chrono::steady_clock::duration m_elapsed{};
  std::thread m_thread; // last: starts after the other members are initialised
};

inline bool waitWaiting(const Admission& adm, std::uint64_t n) {
  return waitUntil([&] { return adm.waiting() == n; });
}

} // namespace svc_test
