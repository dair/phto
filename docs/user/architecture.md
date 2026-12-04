# Architecture Overview

This document describes the internal structure of Imager: how the components relate to each other, how the concurrency model works, and how data flows through the ingestion pipeline and through the rendition path of `imagerd`.

## Component Map

```
┌─────────────────────────────────────────────────────────────┐
│                     Application / CLI                        │
│         imagestore (batch)    imager_cli (interactive)       │
└──────────────────────┬──────────────────────────────────────┘
                       │ calls
                       ▼
┌─────────────────────────────────────────────────────────────┐
│                   imager::Imager  (facade)                   │
│                                                              │
│  addFile / addImage / validateOnly / getImage / deleteImage  │
│  tagImage / untagImage / listImages / getImagesByTags        │
└────────┬──────────────┬──────────────┬──────────────────────┘
         │              │              │
         ▼              ▼              ▼
   Validators      FileStorage    MultiDatabase
   (per-format)   (multi-root)   (per-target DB)
         │              │              │
         ▼              ▼              ▼
  libjpeg/libpng  filesystem      db::Database
  libheif/LibRaw               (per target, SQLite)
  libavformat
  Pure C++ (AAE)

Shared by FileStorage and MultiDatabase:
  ┌──────────────────────────────────────────────┐
  │   coro::ThreadPool  (async fan-out executor)  │
  └──────────────────────────────────────────────┘

Used throughout:
  ┌─────────────────────────────────────────────────────────┐
  │   blob::Blob  (shared-ownership binary buffer)          │
  │   metrics::Metrics  (lock-free pipeline instrumentation) │
  │   config::AppConfig (startup TOML config)               │
  └─────────────────────────────────────────────────────────┘
```

`imagerd` (HTTP daemon, `server/`) is a third client of `imager::Imager`, next to the two CLIs. For image renditions it additionally uses the standalone `transcode/` library (see [`transcode/`](#transcode) and [Serving a Rendition](#data-flow-serving-a-rendition)); `transcode/` does not call `libimager`.

## Libraries and Their Roles

### `config/`

Parses the TOML configuration file into `config::AppConfig`. Uses `toml++` (fetched at build time via CMake FetchContent). The parser throws `std::runtime_error` on any error. Configuration is read once at startup and never reloaded.

### `blob/`

Header-only shared-ownership binary buffer (`blob::Blob`). Provides a two-phase construction pattern: allocate a writable buffer, fill it, then call `freeze()` to make it immutable and safe to share across threads via `std::shared_ptr`. Once frozen, copying is O(1) (reference-count increment only). The blob type is also exposed as `imager::Blob` through the public API headers.

### `coro/`

Header-only C++23 coroutine primitives:

- `coro::Task<T>` — a lazy, move-only coroutine return type
- `coro::ThreadPool` — a fixed-thread pool that accepts coroutine tasks
- `coro::whenAll(...)` — fans out multiple `Task` objects concurrently and awaits all of them
- `coro::blockOn(task)` — runs a coroutine synchronously on the calling thread (bridges the async/sync boundary for the public API)

### `database/`

SQLite wrapper (`db::Database`). Manages the full schema (files, tags, associations, original names, companion records). Thread-safe via a shared mutex (readers use `std::shared_lock`, writers use `std::unique_lock`). Uses WAL journal mode and prepared statements throughout.

### `metrics/`

Lock-free instrumentation primitives: `Histogram`, `Counter`, `Gauge`, `Timer`. All recording operations are single atomic `fetch_add` calls with no allocation. The `Metrics` class is a named collection of all pipeline metrics, owned by `Imager::Impl`.

### `validations/`

One static library per format. Each implements the `validation::IValidator` interface:

```cpp
namespace validation {
    struct ValidationResult { bool valid; std::string error; };
    class IValidator {
    public:
        virtual bool supportsExtension(const std::string& ext) const = 0;
        virtual ValidationResult validate(const uint8_t* data, size_t size) const = 0;
    };
}
```

The factory in `imager/Validators.h` creates and returns all registered validators. Adding a new format requires implementing `IValidator` and registering it in the factory.

### `imager/` (the facade)

The public facade library, `libimager`. Key internal classes:

- `Hasher` — computes SHA256 via OpenSSL
- `FileStorage` — reads and writes files to/from multiple roots in parallel using coroutines
- `MultiDatabase` — fans out all writes to multiple `db::Database` instances in parallel; reads always go to `m_dbs[0]`
- `Imager::Impl` — the private implementation holding the thread pool, storage, database fan-out, validators, and metrics

### `transcode/`

Image renditions for `GET /items/{id}/content` ([plan 0023](../plan/0023.TRANSCODING.md), namespace `transcode`). A standalone static library with no Crow or `libimager` dependency; it links only libjpeg, libpng, libheif and LibRaw, which the validators already use, so transcoding adds no new library. Components:

| Component | Role |
|-----------|------|
| `Negotiation`, `Accept`, `Parse`, `Mime` | Pure function `(source format, size, format, Accept)` to `Original`, `Derivative{preset, format}` or an error (400/406/415); `Vary` decision |
| `Exif`, `Image`, `Resampler`, `Orient` | Orientation tag reader, 8-bit pixel buffer, box + Lanczos-3 downscale, the eight EXIF transforms |
| `JpegCodec`, `PngCodec`, `HeicDecoder`, `NefDecoder` | One translation unit per library (their C headers collide); probe, decode, encode |
| `Pipeline` | Probe, pixel cap, memory estimate, cheapest decode path, resize, orient, encode; falls back to the primary image when an embedded HEIC thumbnail or NEF preview is damaged |
| `DerivativeCache` | Filesystem cache at `<cache_dir>/r1/<id[0:2]>/<id>.<preset>.<jpg\|png>`; atomic publish, mtime-based LRU eviction, purge, startup sweep |
| `Admission` | Job slots, memory budget and a bounded FIFO wait queue |
| `TranscodeService` | Facade: single-flight per key, negative cache, eager/warm queue and worker, metrics snapshot, soft and hard shutdown |

`transcode/tools/` holds two measurement programs, `transcode_genfixtures` and `transcode_measure`, which produced the figures in [Deployment: Rendition memory](DEPLOYMENT.md#rendition-memory). They are not installed.

### `server/` and `auth/`

`imagerd` (`server/`, namespace `server`) is a Crow HTTP(S) daemon over the `Imager` facade; `auth/` holds the user store, JWT `TokenService`, password hashing and `MediaUrlSigner`. See [REST API](API.md) and [Deployment](DEPLOYMENT.md). The parts that matter for renditions are below.

### `imagestore/`

The batch import CLI. Reads paths from stdin, dispatches each to `libimager` with bounded concurrency (via `std::counting_semaphore`), and reports progress. Composed of `ProgressReporter`, `ErrorFile`, `Stats`, and display-mode helpers.

---

## Data Flow: Ingesting a File

### `addFile(path)` Pipeline

```
1.  Read file from disk into Blob          (coro, thread pool, metrics: stage_read)
    ↓
2.  Validate format                         (coro, validator for extension, metrics: validate)
    ↑ concurrent with step 3
3.  Compute SHA256 hash                     (coro, Hasher, metrics: hash)
    ↓ (join after both complete)
4.  Acquire write mutex                     (metrics: mutex_wait)
    ↓
5.  Check for duplicate in database         (db::Database read, metrics: dedup_check)
    → if duplicate: release mutex, return DuplicateFile with the existing id
    ↓
6.  Write file to all storage roots         (coro, FileStorage, fan-out across roots, metrics: storage_write)
    ↓
7.  Insert record into all databases        (coro, MultiDatabase, fan-out, metrics: db_insert)
    ↓
8.  Release write mutex
    ↓
9.  Return AddResult{Ok, sha256_id}
```

Steps 2 and 3 (validate + hash) run **concurrently** — two coroutines are launched with `coro::whenAll`. Steps 6 and 7 (storage write + DB insert) fan out across all configured targets in parallel.

### `addImage(blob, filename)` Pipeline

Identical to `addFile` but step 1 (disk read) is skipped — the caller provides the `Blob` directly.

### Streaming path (files above 8 MB)

`addFile` reads files of 8 MB or less into a `Blob` as shown above. Larger files are not loaded: they are hashed and validated in chunks of at most 4 MB by stream validators and `StreamHasher`, then copied to each root from disk, so file I/O memory stays bounded: one 4 MB chunk while hashing, then a 4 MB buffer per target root while writing (the roots are written in parallel). The validator's decoder memory (estimated at under 1 MB for PNG; measured at about 60-80 MiB per concurrent 12 MP HEIC decode) comes on top; see [DEPLOYMENT.md](DEPLOYMENT.md#large-uploads-and-memory). Formats without a stream validator get `UnsupportedFormat` above 8 MB, and `.aae` sidecars get `TooLarge`. See plan [0017](../plan/0017.LARGE_FILES.md).

### `validateOnly(blob, filename)` and `validateOnlyFile(path, filename)` Pipelines

Steps 2–5 only. Steps 6 and 7 (write and insert) are skipped. `validateOnly` takes bytes already in memory; `validateOnlyFile` reads from disk with the same 8 MB split as `addFile` and is what `imagestore --dry-run` uses.

---

## Concurrency Model

### Internal Thread Pool

`Imager::Impl` owns one `coro::ThreadPool` shared by `FileStorage` and `MultiDatabase`. The pool size is not currently configurable; it is sized internally.

Coroutines schedule work onto the thread pool using `co_await pool.schedule()`. This means the thread pool is the executor for all asynchronous work inside the library.

### Write Serialization

A single `std::mutex` (`writeMutex`) serializes the dedup check and write across all threads. This guarantees that:

1. No two concurrent `addImage` calls can both pass the dedup check for the same file.
2. The dedup check and write are atomic from the perspective of concurrent callers.

This is a deliberate design choice: the mutex is held only during the dedup check and the write operations themselves, not during validation and hashing (which run before the mutex is acquired). For a typical mix of file sizes, lock contention is low.

### Coroutine Fan-Out

Storage writes and database inserts use `coro::whenAll` to run all N targets in parallel:

```cpp
// Conceptual sketch of what MultiDatabase does
std::vector<coro::Task<void>> tasks;
for (auto& db : m_dbs) {
    tasks.push_back(db.insertFile(id, name, size, ext));
}
co_await coro::whenAll(std::move(tasks));
```

A failure in any task causes the whole `whenAll` to fail, which triggers the rollback path.

### Public API is Synchronous

All `imager::Imager` methods are synchronous from the caller's perspective. Internally they use `coro::blockOn()` to run coroutines to completion on the calling thread. Callers do not need to know about coroutines.

---

## Multi-Root Storage Model

Each target in the configuration corresponds to one `db::Database` instance (managed by `MultiDatabase`) and one storage root path (managed by `FileStorage`).

All writes happen in parallel to all targets. All reads go to the first target (`m_dbs[0]` / the first root). If the first root is unavailable for a read, `FileStorage` retries the remaining roots in order.

The invariant is: **all targets contain exactly the same set of files and database records**. This is enforced by the all-or-nothing write protocol.

---

## Error Handling and Rollback

### Storage Write Failure

If a file write fails on any root after succeeding on others, `FileStorage` deletes the successfully-written copies. The `addImage` call returns `StorageError`.

### Database Insert Failure

If a database insert fails on any database after succeeding on others, `MultiDatabase` deletes the records from the successful databases. If the storage write has already completed, the file is also removed from all storage roots. The `addImage` call returns `DatabaseError`.

### Partial Rollback Limitations

Rollback is best-effort in the sense that the compensation operations (deleting written files, removing inserted records) are attempted but not themselves retried on failure. In practice, a rollback failure would only occur if the same storage or database error that caused the original failure also affects the cleanup — an unusual scenario.

---

## Data Flow: Serving a Rendition

`GET /items/{id}/content` runs on the Crow worker thread that accepted the request:

```
auth (Bearer, or signed media URL)
  -> Imager::getImagePath(id)                         404 if unknown
  -> transcode::negotiate(source, ?size, ?format, Accept)
       Original   -> serve the stored file (Range, 304, ETag "<id>")
       Error      -> 400 / 406 / 415
       Derivative -> ETag "<id>.<preset>.<fmt>.r1"; If-None-Match matches -> 304 (no decode)
                  -> TranscodeService::get
                       cache hit  -> serve the cache file
                       miss       -> single flight (one leader per key)
                                  -> Admission (slot + memory reservation, bounded wait)
                                  -> Pipeline: probe -> decode -> resize -> orient -> encode
                                  -> atomic publish into the cache -> serve
```

- **Negotiation** is a pure function of the stored file's extension, the two query parameters and the `Accept` header. It is evaluated before any file work, and a request with neither parameter skips it and returns the original.
- **Cache.** The id is the SHA-256 of the source bytes, so a derivative is a pure function of `(id, preset, format, pipeline revision)` and cannot go stale. The cache is one evictable directory; losing it costs CPU, never data. A hit never touches `Admission`.
- **Single flight.** Concurrent requests for the same missing key share one job; followers wait on the leader under the same deadline. `Failed` and `TooLarge` results are remembered for 10 minutes, so a pathological file is not decoded repeatedly.
- **Admission.** `max_concurrent` jobs run at once and reserve their estimated memory from `max_memory_mb`. At most `max_waiting` requests queue for up to `wait_timeout_ms`; beyond that the answer is `503` with `Retry-After: 2`.
- **Publish.** The encoded buffer is written to `<cache_dir>/tmp/`, synced and renamed into place, so a reader sees the old state or the complete file. If the cache write fails, the in-memory result is served and the failure is counted.
- **Delete.** After a successful `DELETE /items/{id}` the route purges the item's cache files. Deletes made offline with `imagestore` leave orphans; they are harmless (every request resolves the item first) and are reclaimed by eviction.

### Eager thumbnails and library warm-up

After a `201` from `PUT /items` for an image, the route queues its `thumb` rendition (`eager_thumbnails = true`). One background worker takes jobs only when no request is waiting for a slot (`Admission::tryAcquire`), so interactive requests have priority. The queue is bounded (256); overflow is dropped and the rendition is then generated on first view.

The admin `POST /derivatives/warm` fills the cache for an existing library through the same worker: a server thread pages through the library and submits each image's default rendition, **blocking** (never dropping) while the queue is half full so the other half stays free for uploads. `imagestore` imports do not trigger eager work (a separate process, often another user, and imports stay I/O-bound); use the warm-up after a bulk import. See [Deployment: Warming an existing library](DEPLOYMENT.md#warming-an-existing-library).

### Threading model

Renditions are generated **synchronously on the Crow worker thread** that handles the request, as `PUT /items` already runs `Imager::addFile` there. A Crow handler can only complete its response from its own thread, the `Imager` coroutine pool is sized for ingest I/O (calling `blockOn` from inside it would deadlock), and `transcode/` stays independent of `libimager`. The consequences:

- A worker blocked in a job also delays other keep-alive connections pinned to its `io_context`. `Admission` bounds this, and `imagerd` refuses to start unless `max_concurrent + max_waiting` is less than the effective `[server].threads`, so at least one worker stays free for health checks, listings and cache hits.
- libheif decodes with one thread per job. LibRaw in Debian uses OpenMP, so the systemd unit sets `OMP_NUM_THREADS=2`. A grid HEIC (iPhone, 48 tiles) still starts one decoder thread per tile.
- Cancellation is cooperative: checked per row in JPEG/PNG decode and in the resampler, and through LibRaw's progress callback. A libheif decode cannot be interrupted. `job_timeout_ms` marks a job `Failed`.

**Shutdown has two stages.** On `SIGTERM` the drain starts and `App::beginDrain()` calls `TranscodeService::beginShutdown()`, the **soft stop**: new generation is refused with `503`, admission waiters are woken with `503`, the eager and warm queues are dropped, a running eager or warm job is cancelled, and cache hits are still served. Interactive jobs that are already running are **not** cancelled; they finish, publish and answer `200`, and the drain waits for them within `drain_timeout_s`. After `run()` returns, `shutdown(deadline)` is the **hard stop**: it cancels whatever is still running, joins the eager and eviction threads and the warm-up thread. After a forced exit (code `3`) only `<cache_dir>/tmp/` can contain leftovers, which the next start removes. Keep `drain_timeout_s` at least as long as `job_timeout_ms` if slow renditions should complete during a drain.

### Signed media URLs

Browsers cannot send `Authorization` from `<img src>`, `srcset` or `<video>`. `auth::MediaUrlSigner` lets an authenticated client obtain `contentUrl` values (`GET /items?mediaUrls=true`) of the form `/items/<id>/content?u=<login>&exp=<t>&sig=<mac>`. The middleware accepts them only for `GET`/`HEAD` on `/items/<id>/content` when the request has no `Authorization` header at all. The signature is an HMAC-SHA256 keyed from the JWT secret over the item id, login, expiry, the user's creation time and a digest of the stored password record, so one URL serves every size and format of one item, and deleting, recreating or disabling the user (or changing the password) revokes it. After verification the same user-store lookup as for a Bearer token runs. Expiry is bucketed (`min(6 h, ttl/4)`) so the URL stays stable for browser caches. Details: [REST API](API.md#signed-media-urls); logging precautions: [Deployment](DEPLOYMENT.md#media-urls-and-proxy-logs).

---

## AAE Sidecar Integration

AAE sidecar handling is integrated into `Imager::Impl`. The sidecar detection, parent lookup, orphan storage, relocation logic, and cascade delete are all implemented in `Imager.cpp` using the `original_name` and `file_companion` tables in `MultiDatabase`. Paired sidecars are stored as `<parentHash>_<aaeHash>.aae`, so several AAEs per parent coexist; `storage_id` in `file_companion` is the single source of the on-disk name, which keeps sidecars stored under the legacy `<parentHash>.aae` name readable. See [Storage and Data Model](storage.md#aae-sidecars) for a complete description.

---

## Build Structure

The project uses CMake with a top-level `CMakeLists.txt` that adds each subdirectory as a subproject. The build system is fully modular: each library compiles independently.

```
CMakeLists.txt
  ├── metrics/          → metrics lib
  ├── blob/             → blob lib (header-only)
  ├── coro/             → coro lib (header-only)
  ├── database/         → database lib
  ├── validations/
  │   ├── jpeg/         → libjpeg_validator
  │   ├── png/          → libpng_validator
  │   ├── heic/         → libheic_validator
  │   ├── nef/          → libnef_validator
  │   ├── mov/          → libmov_validator
  │   └── aae/          → libaae_validator
  ├── config/           → config_lib
  ├── transcode/        → transcode_lib (tools/: transcode_genfixtures, transcode_measure)
  ├── auth/             → auth_lib (user store, JWT, media URL signer)
  ├── imager/           → libimager  (links the validators, database, coro, blob, metrics, config)
  ├── imagestore/       → imagestore (executable, links libimager)
  ├── imageradmin/      → imageradmin (executable)
  └── server/           → server_lib, imagerd (executable; links libimager, auth_lib, transcode_lib)
```

All artifacts go to `build/` in the repo root via the default CMake preset.
