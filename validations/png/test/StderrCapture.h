#pragma once

#include <string>

namespace adam7 {

/// Redirects file descriptor 2 into an anonymous temporary file for the lifetime of the object
/// (libpng's default warning/error handlers print to stderr). `finish()` restores stderr and
/// returns everything that was written meanwhile. The destructor restores stderr if `finish()`
/// was not called. Not thread-safe against other code changing fd 2.
class StderrCapture {
public:
  StderrCapture();
  ~StderrCapture();

  StderrCapture(const StderrCapture&) = delete;
  StderrCapture& operator=(const StderrCapture&) = delete;

  std::string finish();

private:
  void restore();

  int m_savedFd{-1};
  int m_captureFd{-1};
};

} // namespace adam7
