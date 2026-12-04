#pragma once

namespace transcode {

/// Outcome of Admission::acquire / tryAcquire.
enum class AdmissionStatus {
  Ok,           ///< a ticket was granted
  Busy,         ///< waiter queue full, wait deadline passed, or (tryAcquire) no free slot/memory or someone waiting
  TooLarge,     ///< the estimate exceeds the whole memory budget
  ShuttingDown, ///< beginShutdown() was called
};

} // namespace transcode
