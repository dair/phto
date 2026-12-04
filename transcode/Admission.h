#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>

#include "types/AdmissionStatus.h"

namespace transcode {

/// Job slots + memory budget with a bounded FIFO wait (plan 0023 §8.1-8.3).
/// A request holds one slot and `bytes` of the budget from grant until its Ticket is released/destroyed.
class Admission {
public:
  using Clock = std::chrono::steady_clock;

  struct Options {
    uint32_t slots{2};                          ///< `max_concurrent`
    uint64_t memoryBytes{uint64_t{1024} << 20}; ///< `max_memory_mb` in bytes
    uint32_t maxWaiting{4};                     ///< `max_waiting`
  };

  /// RAII grant. Move-only; release happens exactly once, on every path (destructor included). Must not outlive
  /// its Admission.
  class Ticket {
  public:
    Ticket() noexcept = default;
    Ticket(Ticket&& other) noexcept;
    Ticket& operator=(Ticket&& other) noexcept;
    Ticket(const Ticket&) = delete;
    Ticket& operator=(const Ticket&) = delete;
    ~Ticket();

    explicit operator bool() const noexcept {
      return m_owner != nullptr;
    }

    uint64_t bytes() const noexcept {
      return m_bytes;
    }

    /// Returns the slot and the bytes now. Idempotent.
    void release() noexcept;

  private:
    friend class Admission;

    Ticket(Admission* owner, uint64_t bytes) noexcept
      : m_owner(owner),
        m_bytes(bytes) {}

    Admission* m_owner{nullptr};
    uint64_t m_bytes{0};
  };

  struct Outcome {
    AdmissionStatus status{AdmissionStatus::Busy};
    Ticket ticket; ///< valid iff status == Ok
  };

  explicit Admission(const Options& options);
  Admission(const Admission&) = delete;
  Admission& operator=(const Admission&) = delete;

  /// Interactive request. Estimate > whole budget: TooLarge at once. Free slot+memory and nobody ahead: granted at
  /// once. Otherwise queued FIFO (strict: a later, smaller request never passes an earlier one) if fewer than
  /// `maxWaiting` are waiting, else Busy at once; Busy when `deadline` passes first. ShuttingDown after
  /// beginShutdown(), also for waiters already queued.
  Outcome acquire(uint64_t bytes, Clock::time_point deadline);

  /// Background request: granted only if nobody is waiting and a slot and the memory are free; else Busy.
  /// Estimate > whole budget: TooLarge. ShuttingDown after beginShutdown().
  Outcome tryAcquire(uint64_t bytes);

  /// Wakes every waiter with ShuttingDown; later calls fail the same way. Tickets stay valid until released.
  void beginShutdown();

  uint64_t running() const;       ///< slots in use
  uint64_t waiting() const;       ///< queued requests
  uint64_t reservedBytes() const; ///< bytes held by tickets

private:
  bool canGrant(uint64_t bytes) const noexcept;
  Outcome grant(uint64_t bytes);
  void release(uint64_t bytes) noexcept;

  Options m_options;
  mutable std::mutex m_mutex;
  std::condition_variable m_cv;
  std::deque<uint64_t> m_queue; ///< sequence numbers of waiters, FIFO
  uint64_t m_nextSeq{0};
  uint64_t m_running{0};
  uint64_t m_reserved{0};
  bool m_shutdown{false};
};

} // namespace transcode
