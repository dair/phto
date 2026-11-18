/* Test-only exact-path read failures and source-version barriers. Never linked
 * into application binaries. Only PHTO_SOURCE_PATH is intercepted, on Linux. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static int selected_path(const char* path) {
  const char* source = getenv("PHTO_SOURCE_PATH");
  return source && path && strcmp(source, path) == 0;
}

static int selected_fd(int fd) {
  char proc[64], path[4096];
  snprintf(proc, sizeof(proc), "/proc/self/fd/%d", fd);
  ssize_t size = readlink(proc, path, sizeof(path) - 1);
  if (size < 0) {
    return 0;
  }
  path[size] = 0;
  return selected_path(path);
}

static void event(const char* kind) {
  int saved = errno;
  const char* path = getenv("PHTO_SOURCE_EVENT");
  if (path) {
    int fd = (int)syscall(SYS_openat, AT_FDCWD, path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
      (void)syscall(SYS_write, fd, kind, strlen(kind));
      (void)syscall(SYS_write, fd, "\n", 1);
      (void)syscall(SYS_close, fd);
    }
  }
  errno = saved;
}

static void barrier(const char* kind) {
  event(kind);
  const char* release = getenv("PHTO_SOURCE_RELEASE");
  const struct timespec delay = {0, 5000000};
  for (int n = 0; release && access(release, F_OK) != 0 && n < 3000; ++n) {
    nanosleep(&delay, NULL);
  }
  if (release && access(release, F_OK) != 0) {
    event("barrier timeout");
    _exit(91);
  }
}

ssize_t read(int fd, void* buffer, size_t size) {
  static _Thread_local ssize_t (*next)(int, void*, size_t);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "read");
    memcpy(&next, &symbol, sizeof(next));
  }
  const char* mode = getenv("PHTO_SOURCE_MODE");
  if (mode && selected_fd(fd)) {
    if (strcmp(mode, "split-read") == 0 && size >= 4ULL * 1024ULL * 1024ULL) {
      static atomic_int paused;
      if (atomic_exchange(&paused, 1) == 0) {
        barrier("hasher before read");
      }
    }
    const char* arm = getenv("PHTO_SOURCE_ARM");
    if (strcmp(mode, "copy-split") == 0 && arm && access(arm, F_OK) == 0 && size >= 4ULL * 1024ULL * 1024ULL) {
      static atomic_int paused;
      if (atomic_exchange(&paused, 1) == 0) {
        barrier("copy before read");
      }
    }
    off_t position = lseek(fd, 0, SEEK_CUR);
    if (strcmp(mode, "read-eio") == 0 && position >= 2048) {
      event("read EIO");
      errno = EIO;
      return -1;
    }
    if (strcmp(mode, "read-eio") == 0 && position >= 0 && position < 2048 && size > (size_t)(2048 - position)) {
      size = (size_t)(2048 - position);
    }
    if (strcmp(mode, "read-short") == 0) {
      if (position >= 2048) {
        event("short read EOF");
        return 0;
      }
      if (position >= 0 && size > (size_t)(2048 - position)) {
        size = (size_t)(2048 - position);
      }
    }
    if (strcmp(mode, "read-eintr") == 0) {
      static atomic_int interrupted;
      if (atomic_exchange(&interrupted, 1) == 0) {
        event("read EINTR");
        errno = EINTR;
        return -1;
      }
    }
  }
  return next(fd, buffer, size);
}

int fclose(FILE* file) {
  static _Thread_local int (*next)(FILE*);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "fclose");
    memcpy(&next, &symbol, sizeof(next));
  }
  const char* fault = getenv("PHTO_SOURCE_MODE");
  int watched = fault && strcmp(fault, "split-read") == 0 && selected_fd(fileno(file));
  int result = next(file);
  if (watched) {
    event("validator source closed");
  }
  return result;
}
