#include "StderrCapture.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>

namespace adam7 {

StderrCapture::StderrCapture() {
  std::fflush(stderr);
  FILE* tmp = std::tmpfile();
  if (!tmp) {
    return; // capture unavailable: leave stderr untouched, finish() returns ""
  }
  int tmpFd = ::dup(fileno(tmp));
  std::fclose(tmp);
  if (tmpFd < 0) {
    return;
  }
  m_savedFd = ::dup(STDERR_FILENO);
  if (m_savedFd < 0 || ::dup2(tmpFd, STDERR_FILENO) < 0) {
    if (m_savedFd >= 0) {
      ::close(m_savedFd);
      m_savedFd = -1;
    }
    ::close(tmpFd);
    return;
  }
  m_captureFd = tmpFd;
}

StderrCapture::~StderrCapture() {
  restore();
  if (m_captureFd >= 0) {
    ::close(m_captureFd);
  }
}

void StderrCapture::restore() {
  if (m_savedFd >= 0) {
    std::fflush(stderr);
    ::dup2(m_savedFd, STDERR_FILENO);
    ::close(m_savedFd);
    m_savedFd = -1;
  }
}

std::string StderrCapture::finish() {
  restore();
  std::string out;
  if (m_captureFd < 0) {
    return out;
  }
  char buf[4096];
  off_t pos = 0;
  for (;;) {
    ssize_t n = ::pread(m_captureFd, buf, sizeof(buf), pos);
    if (n <= 0) {
      break;
    }
    out.append(buf, static_cast<size_t>(n));
    pos += n;
  }
  return out;
}

} // namespace adam7
