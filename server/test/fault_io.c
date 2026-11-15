/* Plan 0025 test-only POSIX fault injection. Never linked into application binaries.
 * LD_PRELOAD plus an exact temporary-root prefix limits errors to owned media files.
 * Injected ENOSPC is not evidence of a real capacity-limited filesystem test.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

static int selected(int fd) {
  const char *prefix = getenv("PHTO_FAULT_PREFIX");
  const char *armed = getenv("PHTO_FAULT_ARM");
  if (!prefix || !*prefix || (armed && access(armed, F_OK) != 0)) return 0;
  char proc[64], path[4096];
  snprintf(proc, sizeof(proc), "/proc/self/fd/%d", fd);
  ssize_t n = readlink(proc, path, sizeof(path) - 1);
  if (n < 0) return 0;
  path[n] = 0;
  size_t size = strlen(prefix);
  return strncmp(path, prefix, size) == 0 && (path[size] == '/' || path[size] == 0);
}

static void evidence(const char *kind) {
  int saved = errno;
  const char *name = getenv("PHTO_FAULT_EVENT");
  if (name) {
    int fd = (int)syscall(SYS_openat, AT_FDCWD, name, O_WRONLY|O_CREAT|O_APPEND, 0600);
    if (fd >= 0) {
      (void)syscall(SYS_write, fd, kind, strlen(kind));
      (void)syscall(SYS_write, fd, "\n", 1);
      (void)syscall(SYS_close, fd);
    }
  }
  errno = saved;
}

static size_t allowance(int fd, size_t count) {
  const char *mode = getenv("PHTO_FAULT_MODE");
  if (!mode || strcmp(mode, "enospc") || !selected(fd)) return count;
  const char *setting = getenv("PHTO_FAULT_AFTER");
  unsigned long long limit = setting ? strtoull(setting, NULL, 10) : 2048;
  off_t pos = lseek(fd, 0, SEEK_CUR);
  if (pos < 0) return count;
  if ((unsigned long long)pos >= limit) {
    evidence("injected ENOSPC");
    return 0;
  }
  unsigned long long remaining = limit - (unsigned long long)pos;
  if (count > remaining) {
    evidence("injected ENOSPC partial write");
    return (size_t)remaining;
  }
  return count;
}

ssize_t write(int fd, const void *buffer, size_t size) {
  static _Thread_local ssize_t (*next)(int, const void *, size_t);
  if (!next) { void *symbol = dlsym(RTLD_NEXT, "write"); memcpy(&next, &symbol, sizeof(next)); }
  size_t permitted = allowance(fd, size);
  if (size && !permitted) { errno = ENOSPC; return -1; }
  return next(fd, buffer, permitted);
}

ssize_t writev(int fd, const struct iovec *vectors, int count) {
  static _Thread_local ssize_t (*next)(int, const struct iovec *, int);
  if (!next) { void *symbol = dlsym(RTLD_NEXT, "writev"); memcpy(&next, &symbol, sizeof(next)); }
  size_t size = 0;
  for (int i = 0; i < count; ++i) size += vectors[i].iov_len;
  size_t permitted = allowance(fd, size);
  if (size && !permitted) { errno = ENOSPC; return -1; }
  if (permitted == size) return next(fd, vectors, count);
  struct iovec *limited = calloc((size_t)count, sizeof(*limited));
  if (!limited) { errno = ENOMEM; return -1; }
  int used = 0;
  for (int i = 0; i < count && permitted; ++i) {
    limited[used] = vectors[i];
    if (limited[used].iov_len > permitted) limited[used].iov_len = permitted;
    permitted -= limited[used].iov_len;
    ++used;
  }
  ssize_t result = next(fd, limited, used);
  free(limited);
  return result;
}

int fclose(FILE *file) {
  static _Thread_local int (*next)(FILE *);
  if (!next) { void *symbol = dlsym(RTLD_NEXT, "fclose"); memcpy(&next, &symbol, sizeof(next)); }
  const char *mode = getenv("PHTO_FAULT_MODE");
  int fail = mode && strcmp(mode, "close") == 0 && selected(fileno(file));
  int result = next(file);
  if (fail) { evidence("injected close EIO"); errno = EIO; return EOF; }
  return result;
}

int close(int fd) {
  static _Thread_local int (*next)(int);
  if (!next) { void *symbol = dlsym(RTLD_NEXT, "close"); memcpy(&next, &symbol, sizeof(next)); }
  const char *mode = getenv("PHTO_FAULT_MODE");
  int fail = mode && strcmp(mode, "close") == 0 && selected(fd);
  int result = next(fd);
  if (fail) { evidence("injected close EIO"); errno = EIO; return -1; }
  return result;
}
