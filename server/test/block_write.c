/* Test-only phase barrier. LD_PRELOAD; never linked into application binaries.
 * An exact owned-path prefix and explicit arm/release/event files are required.
 * PHTO_BLOCK_OP chooses write (default), write-prefix, close, rename or unlink; only the first
 * selected operation in a process pauses. PHTO_BLOCK_AFTER optionally requires
 * the file offset to reach a byte boundary before write/close can pause.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

static _Atomic int paused;

static int matching_path(const char* path) {
  const char* prefix = getenv("PHTO_BLOCK_PREFIX");
  if (!path || !prefix || !*prefix) {
    return 0;
  }
  size_t size = strlen(prefix);
  return strncmp(path, prefix, size) == 0 && (path[size] == '/' || path[size] == 0);
}

static int descriptor_path(int fd, char path[4096]) {
  char proc[64];
  snprintf(proc, sizeof(proc), "/proc/self/fd/%d", fd);
  ssize_t size = readlink(proc, path, 4095);
  if (size < 0) {
    return 0;
  }
  path[size] = 0;
  return matching_path(path);
}

static void barrier(const char* operation, const char* path, int fd) {
  const char* selected = getenv("PHTO_BLOCK_OP");
  const char* arm = getenv("PHTO_BLOCK_ARM");
  const char* release = getenv("PHTO_BLOCK_RELEASE");
  const char* event = getenv("PHTO_BLOCK_EVENT");
  if (!selected) {
    selected = "write";
  }
  if (strcmp(selected, operation) || !arm || !release || !event || access(arm, F_OK) != 0 || !matching_path(path)) {
    return;
  }
  const char* after = getenv("PHTO_BLOCK_AFTER");
  if (fd >= 0 && after) {
    off_t offset = lseek(fd, 0, SEEK_CUR);
    if (offset < 0 || (unsigned long long)offset < strtoull(after, NULL, 10)) {
      return;
    }
  }
  int expected = 0;
  if (!atomic_compare_exchange_strong(&paused, &expected, 1)) {
    return;
  }
  int saved = errno;
  int output = (int)syscall(SYS_openat, AT_FDCWD, event, O_WRONLY | O_CREAT | O_APPEND, 0600);
  if (output >= 0) {
    (void)syscall(SYS_write, output, operation, strlen(operation));
    (void)syscall(SYS_write, output, " ", 1);
    (void)syscall(SYS_write, output, path, strlen(path));
    (void)syscall(SYS_write, output, "\n", 1);
    (void)syscall(SYS_close, output);
  }
  /* A forgotten release must fail the owning test rather than hang indefinitely. */
  struct timespec start, now;
  clock_gettime(CLOCK_MONOTONIC, &start);
  while (access(release, F_OK) != 0) {
    usleep(1000);
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (now.tv_sec - start.tv_sec >= 30) {
      _exit(97);
    }
  }
  errno = saved;
}

/* For a write-prefix phase, preserve the bytes already passed to the real
 * kernel write, then pause exactly at the requested offset before the rest.
 * The ordinary write mode above remains a before-syscall barrier.
 */
static size_t prefix_size(int fd, size_t size) {
  const char* operation = getenv("PHTO_BLOCK_OP");
  const char* arm = getenv("PHTO_BLOCK_ARM");
  if (!operation || strcmp(operation, "write-prefix") || atomic_load(&paused) || !arm || access(arm, F_OK) != 0) {
    return 0;
  }
  const char* setting = getenv("PHTO_BLOCK_AFTER");
  unsigned long long boundary = setting ? strtoull(setting, NULL, 10) : 4096;
  off_t offset = lseek(fd, 0, SEEK_CUR);
  if (offset < 0 || (unsigned long long)offset >= boundary) {
    return 0;
  }
  unsigned long long left = boundary - (unsigned long long)offset;
  return left <= size ? (size_t)left : 0;
}

ssize_t write(int fd, const void* buffer, size_t size) {
  static _Thread_local ssize_t (*next)(int, const void*, size_t);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "write");
    memcpy(&next, &symbol, sizeof(next));
  }
  char path[4096];
  if (descriptor_path(fd, path)) {
    size_t prefix = prefix_size(fd, size);
    if (prefix) {
      ssize_t first = next(fd, buffer, prefix);
      if (first < 0 || (size_t)first != prefix) {
        return first;
      }
      barrier("write-prefix", path, fd);
      if (prefix == size) {
        return first;
      }
      ssize_t rest = next(fd, (const char*)buffer + prefix, size - prefix);
      return rest < 0 ? first : first + rest;
    }
    barrier("write", path, fd);
  }
  return next(fd, buffer, size);
}

ssize_t writev(int fd, const struct iovec* vectors, int count) {
  static _Thread_local ssize_t (*next)(int, const struct iovec*, int);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "writev");
    memcpy(&next, &symbol, sizeof(next));
  }
  char path[4096];
  if (descriptor_path(fd, path)) {
    size_t size = 0;
    for (int i = 0; i < count; ++i) {
      size += vectors[i].iov_len;
    }
    size_t prefix = prefix_size(fd, size);
    if (prefix) {
      struct iovec* parts = calloc((size_t)count, sizeof(*parts));
      if (!parts) {
        errno = ENOMEM;
        return -1;
      }
      size_t remaining = prefix;
      int used = 0;
      for (int i = 0; i < count && remaining; ++i) {
        parts[used] = vectors[i];
        if (parts[used].iov_len > remaining) {
          parts[used].iov_len = remaining;
        }
        remaining -= parts[used].iov_len;
        ++used;
      }
      ssize_t first = next(fd, parts, used);
      if (first < 0 || (size_t)first != prefix) {
        free(parts);
        return first;
      }
      barrier("write-prefix", path, fd);
      if (prefix == size) {
        free(parts);
        return first;
      }
      size_t skip = prefix;
      used = 0;
      for (int i = 0; i < count; ++i) {
        if (skip >= vectors[i].iov_len) {
          skip -= vectors[i].iov_len;
          continue;
        }
        parts[used] = vectors[i];
        parts[used].iov_base = (char*)parts[used].iov_base + skip;
        parts[used].iov_len -= skip;
        skip = 0;
        ++used;
      }
      ssize_t rest = next(fd, parts, used);
      free(parts);
      return rest < 0 ? first : first + rest;
    }
    barrier("write", path, fd);
  }
  return next(fd, vectors, count);
}

int close(int fd) {
  static _Thread_local int (*next)(int);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "close");
    memcpy(&next, &symbol, sizeof(next));
  }
  char path[4096];
  if (descriptor_path(fd, path)) {
    barrier("close", path, fd);
  }
  return next(fd);
}

int fclose(FILE* file) {
  static _Thread_local int (*next)(FILE*);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "fclose");
    memcpy(&next, &symbol, sizeof(next));
  }
  char path[4096];
  int fd = fileno(file);
  if (descriptor_path(fd, path)) {
    barrier("close", path, fd);
  }
  return next(file);
}

int rename(const char* old_path, const char* new_path) {
  static _Thread_local int (*next)(const char*, const char*);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "rename");
    memcpy(&next, &symbol, sizeof(next));
  }
  if (matching_path(old_path)) {
    barrier("rename", old_path, -1);
  } else if (matching_path(new_path)) {
    barrier("rename", new_path, -1);
  }
  return next(old_path, new_path);
}

int unlink(const char* path) {
  static _Thread_local int (*next)(const char*);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "unlink");
    memcpy(&next, &symbol, sizeof(next));
  }
  barrier("unlink", path, -1);
  return next(path);
}

int remove(const char* path) {
  static _Thread_local int (*next)(const char*);
  if (!next) {
    void* symbol = dlsym(RTLD_NEXT, "remove");
    memcpy(&next, &symbol, sizeof(next));
  }
  barrier("unlink", path, -1);
  return next(path);
}
