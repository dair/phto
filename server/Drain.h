#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace server {

/// Graceful-shutdown bookkeeping: counts requests in flight and records whether the server is draining.
/// A request is in flight from the moment its headers are complete (Crow header filter) until Crow destroys or
/// resets it (response written, or the client went away): each request holds a Token in request::user_data.
class DrainGate {
public:
  /// RAII in-flight marker. Not movable: it lives in a heap-allocated per-request state.
  class Token {
  public:
    explicit Token(DrainGate& gate) noexcept
      : m_gate(gate) {
      ++m_gate.m_inFlight;
    }

    ~Token() {
      m_gate.release();
    }

    Token(const Token&) = delete;
    Token& operator=(const Token&) = delete;

  private:
    DrainGate& m_gate;
  };

  /// From now on draining() is true. Idempotent.
  void begin() noexcept {
    m_draining = true;
  }

  bool draining() const noexcept {
    return m_draining;
  }

  int64_t inFlight() const noexcept {
    return m_inFlight;
  }

  /// Waits until no request is in flight or `deadline` passes; true if idle.
  bool waitIdle(std::chrono::steady_clock::time_point deadline) {
    std::unique_lock lock{m_mu};
    return m_cv.wait_until(lock, deadline, [this] { return m_inFlight == 0; });
  }

private:
  void release() noexcept {
    if (--m_inFlight == 0 && m_draining) {
      std::lock_guard lock{m_mu}; // pairs with the predicate check in waitIdle(): no lost wake-up
      m_cv.notify_all();
    }
  }

  std::atomic<int64_t> m_inFlight{0};
  std::atomic<bool> m_draining{false};
  std::mutex m_mu;
  std::condition_variable m_cv;
};

} // namespace server
