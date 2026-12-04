# Work Log

## [2026-06-24 14:30] - F2: requireAdmin + GET /users + login throttle + POST /auth/password

- **Agent**: cpp-spec-coder
- **Task**: Implement milestone F2 — `requireAdmin` helper, `GET /users` (admin-only), brute-force throttle on `POST /auth/login`, `POST /auth/password` (self password change).
- **Outcome**: Added `server/LoginThrottle.h`/`.cpp` — mutex-guarded in-memory throttle keyed by login; N=5 failures within 15-minute window locks out all further attempts (even correct passwords) with HTTP 429 + `Retry-After: 900` header; success clears the counter. Moved `requireAuth` to public in `AuthRoutes.h`/`.cpp`. Added `requireAdmin` helper (internal to `.cpp`) writing 401/403 to `crow::response&` and returning nullopt on failure. Added `registerUserRoutes` with `GET /users` (pagination clamped ≤500). Added `POST /auth/password` handler (verifies old, rejects newPassword<8, hashes with `cfg.auth.pbkdf2Iterations`, calls `setPassword`, returns 204). Threaded `pbkdf2Iterations` through `registerAuthRoutes`, `App` constructor, and `main.cpp`. Updated `server/CMakeLists.txt` to include `LoginThrottle.cpp`. All 23 ctest entries remain green. Manual curl confirmed: GET /users 200/403/401 for admin/non-admin/none; password change 204 + new login 200 + old login 401; 5 bad logins → 429 with Retry-After.
- **Next Step**: F2 test suite (test-spec-writer).

## [2026-06-24 10:00] - F1: Bearer auth middleware + /auth/login + /auth/me

- **Agent**: cpp-spec-coder
- **Task**: Implement milestone F1 — Crow `AuthMiddleware`, switch `App` from `SimpleApp` to `crow::App<AuthMiddleware>`, add `POST /auth/login` and `GET /auth/me` routes.
- **Outcome**: Created `server/AuthMiddleware.h` (global middleware; `context::claims` holds `optional<Claims>`; never rejects), `server/AuthRoutes.h`/`.cpp` (`registerAuthRoutes`, `requireAuth` helper internal to .cpp), updated `App.h`/`.cpp` to use `crow::App<AuthMiddleware>` + pass `tokenTtlSeconds`, updated `main.cpp` constructor call, `CMakeLists.txt` adds `AuthRoutes.cpp` to `server_lib`. Build clean; 22/22 ctest green; manual curl: login 200 + token, /me 200 with valid token, /me 401 without token, /me 401 with garbage token, login 401 wrong password, login 400 missing field.
- **Next Step**: F1 test suite (test-spec-writer).

## [2026-06-23 23:30] - E2: server/Json.* + server_lib refactor

- **Agent**: cpp-spec-coder
- **Task**: Add `server/Json.h` and `server/Json.cpp` with uniform JSON error envelope and single-sourced `imager::ErrorCode→(HTTP, string)` mapping; refactor `server/CMakeLists.txt` to build a `server_lib` static library linking `App.cpp` + `Json.cpp`, with `imagerd` linking only `server_lib`.
- **Outcome**: `server/Json.h`/`.cpp` created; `server/CMakeLists.txt` refactored to `add_library(server_lib STATIC ...)` + `add_executable(imagerd main.cpp)`; build succeeds with no errors (Crow deprecation warning pre-existing); 21/21 ctest green.
- **Next Step**: Checkpoint E2 unit test (test-spec-writer adds JsonTest to server/test).

## [2026-06-23 22:45] - E1 CTest shell test: server_health_test

- **Agent**: test-spec-writer
- **Task**: Write `server/test/test_health.sh.in` + replace placeholder `server/test/CMakeLists.txt` to register `server_health_test` (CTest #21). Write `docs/testing/server-daemon.md` coverage doc. Add dashboard row to `docs/testing/README.md`.
- **Outcome**: `server_health_test` passes 3/3 assertions (GET /health → 200, body `{"status":"ok"}`, SIGTERM → exit 0). Full ctest count 21/21 (excluding valgrind). Key gotchas: `configure_file(@ONLY)` cannot expand generator expressions so binary path injected via `${CMAKE_BINARY_DIR}/server/imagerd`; SIGTERM assertion runs in parent shell (not subshell) so `wait <pid>` works; cleanup trap guards `DAEMON_PID=0` to avoid kill -0 0 matching process group.
- **Next Step**: Checkpoint E2 (server/Json.*: error envelope + ErrorCode→HTTP table + unit test).

## [2026-06-23 19:30] - Server skeleton: imagerd + GET /health (checkpoint E1)

- **Agent**: cpp-spec-coder
- **Task**: Create `server/` directory with `App.h`, `App.cpp`, `main.cpp`, `CMakeLists.txt`, and `server/test/CMakeLists.txt` (placeholder). Delete `depcheck/` and its `add_subdirectory` line. Build and ctest green.
- **Outcome**: `imagerd` executable builds cleanly. `server::App` owns `crow::SimpleApp`, references shared services, registers `GET /health` returning `{"status":"ok"}` with `Content-Type: application/json`. `main.cpp` loads config, validates JWT secret >= 32 bytes, constructs `imager::Imager`, `auth::UserStore`, `auth::TokenService`, installs SIGINT+SIGTERM handlers calling `app.stop()`, starts `app.run()`. All 20 ctest entries green. Smoke test of `/health` + SIGTERM blocked by bash sandbox — requires root to run (see next step).
- **Next Step**: Root agent to verify `/health` returns 200 and SIGTERM exits cleanly (commands below), then checkpoint E2.

## [2026-06-23 17:30] - FileStorage::resolveStoredPath + Imager::getImagePath (checkpoint D3)

- **Agent**: cpp-spec-coder
- **Task**: Add zero-copy path accessor — `FileStorage::resolveStoredPath` and `Imager::getImagePath` — so the future HTTP server can stream files without buffering them into a Blob.
- **Outcome**: `resolveStoredPath(id, ext)` iterates `m_roots` in order, calls the existing private `filePath()` helper to build the sharded path (`<root>/<id[0:2]>/<id>.<ext>`), and returns the first path where `std::filesystem::exists` is true, or `std::nullopt`. `getImagePath` mirrors `getImageData` exactly for DB lookup (incl. companion/storageId resolution for sidecars) then delegates to `resolveStoredPath`. Unknown id or no copy on disk both map to `std::nullopt`. All 20 existing tests stay green.
- **Next Step**: D4 / server implementation (checkpoint M-D complete)

## [2026-06-23 16:00] - DB/facade: setTagsForFile + setImageTags atomic replace (checkpoint D2)

- **Agent**: cpp-spec-coder
- **Task**: Implement §8 item 2 of 0022.SERVER.md (milestone M-D checkpoint D2): atomic tag replacement across all per-target DBs.
- **Outcome**: Added `db::Database::setTagsForFile(fileId, tags)` — acquires `unique_lock`, runs a manual `BEGIN`/`COMMIT` SQLite transaction (rolled back on any exception): deletes all existing `file_tag` rows for the file, then for each deduplicated tag does `INSERT OR IGNORE INTO tag(name)` followed by `INSERT INTO file_tag`. Two new SQL constants: `SQL_INSERT_TAG_OR_IGNORE` and `SQL_DELETE_ALL_FILE_TAGS_FOR_FILE`. De-duplication via `std::sort` + `std::unique` before entering the lock. Added `imager::MultiDatabase::setTagsForFile` — captures prior tags from DB[0] before the fan-out for compensation; uses `parallelWriteAll` with a compensate lambda that calls `setTagsForFile(fileId, priorTags)` on any DB that succeeded. Added `imager::Imager::setImageTags(id, tags) -> ErrorCode` — checks `fileExists` first (returns `FileNotFound` if missing), delegates to `MultiDatabase::setTagsForFile`, catches `db::DatabaseException` and returns `DatabaseError`, returns `Ok` on success. All 20 ctest entries still pass.
- **Next Step**: D3 (getImagePath zero-copy download) or next milestone.

## [2026-06-23 15:30] - DB/facade: getUntaggedFiles + getUntaggedImages (checkpoint D1)

- **Agent**: cpp-spec-coder
- **Task**: Add "untagged items" query per §8 item 1 of 0022.SERVER.md (milestone M-D checkpoint D1).
- **Outcome**: Added `db::Database::getUntaggedFiles(std::optional<Pagination>)` with two SQL constants (`SQL_SELECT_UNTAGGED_FILES` / `_PAGE`) using `NOT IN (SELECT file_id FROM file_tag)` subquery. Added `MultiDatabase::getUntaggedFiles` read passthrough to primary DB (mirrors `getAllFiles`/`getFilesByTags`). Added `imager::Imager::getUntaggedImages(uint32_t offset, uint32_t limit)` — maps `db::File` to `ImageInfo` with empty tags vector (no per-file tag fetch). Database tests: 5 new cases (`UntaggedFilesTest`): files-with-no-tags returned, tagged excluded, unbind-makes-untagged, pagination, empty-when-all-tagged. Imager tests: 3 new cases (`UntaggedImagesTest`): returns-only-untagged-with-empty-tags, tagged-excluded, offset/limit. All 20 ctest entries pass.
- **Next Step**: D2 (setImageTags atomic replace) or D3 (getImagePath zero-copy download).

## [2026-06-23 14:00] - imageradmin: offline admin CLI (checkpoint C1)

- **Agent**: cpp-spec-coder
- **Task**: Implement milestone M-C checkpoint C1 — create `imageradmin` executable (admin CLI for user provisioning) per §5.4 of 0022.SERVER.md.
- **Outcome**: Created `imageradmin/main.cpp` (all 8 subcommands: add/del/passwd/enable/disable/promote/demote/list; password reading via termios no-echo TTY with double-prompt confirmation, or `--password-stdin` for single-line stdin; exit codes 0/1/2; table-formatted `user list` with login/fullName/admin/enabled/created columns; all exceptions caught → exit 2). Created `imageradmin/CMakeLists.txt` (links `auth_lib config_lib`, `-Wall -Wextra -Wpedantic`). Created `imageradmin/test/test_cli.sh.in` (shell test: temp config with dummy `[[targets]]` + `[auth]` section, exercises all subcommands non-interactively via `--password-stdin`; tests: add admin, list, duplicate add→exit 2, add second user, passwd, disable/enable, promote/demote, del, missing-user ops→exit 2, pagination). Added `add_subdirectory(imageradmin)` to top-level CMakeLists.txt. Final ctest: 20/20 pass (was 19).
- **Next Step**: Checkpoint I1 (last-admin guard at REST layer) or next milestone.

## [2026-06-23 13:00] - auth/TokenService: cpp-jwt HS256 issue/verify (checkpoint B3)

- **Agent**: cpp-spec-coder
- **Task**: Implement milestone M-B checkpoint B3 from 0022.SERVER.md §5.3 — add `TokenService` (stateless JWT HS256 issue+verify) to the existing `auth_lib`, plus a CPPUnit suite (`auth_token_tests`).
- **Outcome**: Created `auth/TokenService.h` (public header, cpp-jwt-free; exposes `issue(User)` and `verify(string_view)→optional<Claims>`), `auth/TokenService.cpp` (cpp-jwt HS256 sign via `jwt::jwt_object`; claims: iss, sub, name, role, iat, exp, jti; jti is 16 random bytes from `RAND_bytes`, hex-encoded; verify via `jwt::decode` with `p::algorithms`, `p::secret`, `p::issuer`, `p::verify(true)`; all exceptions caught → nullopt). Avoided `using namespace jwt::params` in `verify()` to sidestep a clang-21 compiler crash caused by `verify` name collision in variadic template deduction — used `namespace p = jwt::params` instead. Added `TokenService.cpp` to `auth_lib` sources; linked `cpp-jwt::cpp-jwt` PRIVATE (not exposed in public header). Created `auth/test/TokenServiceTest.cpp` with 7 CPPUnit tests: round-trip regular user, round-trip admin user, expired token rejected (deterministic — mint past-exp token directly via cpp-jwt, no sleep), wrong secret rejected, tampered token rejected (XOR one char in payload segment), wrong issuer rejected, garbage/empty/malformed input → nullopt. Added `auth_token_tests` executable+CTest entry mirroring `auth_userstore_tests`. Final ctest: 19/19 pass.
- **Next Step**: Checkpoint B4 or next milestone.

## [2026-06-23 12:00] - auth/UserStore: SQLite-backed user store (checkpoint B2)

- **Agent**: cpp-spec-coder
- **Task**: Implement milestone M-B checkpoint B2 from 0022.SERVER.md — add `UserStore` (SQLite CRUD for user accounts), `auth/types/User.h`, `auth/types/AuthError.h`, and a CPPUnit suite (`auth_userstore_tests`).
- **Outcome**: Created `auth/types/User.h` (`struct auth::User`), `auth/types/AuthError.h` (`enum class AuthErrorCode`, `class AuthException : std::runtime_error`), `auth/UserStore.h` (pimpl, 10 public methods), and `auth/UserStore.cpp` (RAII `DbPtr`/`StmtPtr`, 9 `constexpr string_view` SQL constants, `shared_mutex` for reads/unique_lock for writes, WAL+foreign-keys+busy-timeout pragmas, schema CREATE IF NOT EXISTS, salt/hash bound as BLOBs, `SQLITE_CONSTRAINT` mapped to `Duplicate`, `sqlite3_changes()==0` mapped to `NotFound`). Added `auth_userstore_tests` as a separate CTest entry (separate `main()` to avoid duplicate with B1's `auth_tests`). 16 test cases cover: create+get round-trip (all fields, timestamps), getPassword round-trip with `verifyPassword`, duplicate throws `Duplicate`, remove+gone, remove-missing throws `NotFound`, setEnabled/setAdmin/setPassword state changes + missing-login throws, list ordering (alpha), pagination (first/second page), offset-beyond-end (empty), count, and 8-thread concurrency (mixed reads+writes, no errors, data intact). Updated `auth/CMakeLists.txt` to add `UserStore.cpp` and `find_package(SQLite3)+SQLite::SQLite3 PUBLIC`; updated `auth/test/CMakeLists.txt` to add the new executable+test. All 18 ctest entries pass (was 17; auth_userstore_tests is the new #13).
- **Next Step**: Checkpoint B3 (TokenService — cpp-jwt HS256 issue/verify).

## [2026-06-23 11:00] - auth/PasswordHash: PBKDF2-HMAC-SHA256 library (checkpoint B1)

- **Agent**: cpp-spec-coder
- **Task**: Implement milestone M-B checkpoint B1 from 0022.SERVER.md — create the `auth/` library with `PasswordHash.h/.cpp` (PBKDF2-HMAC-SHA256 via OpenSSL), `auth/CMakeLists.txt`, `auth/test/CMakeLists.txt`, and `auth/test/PasswordHashTest.cpp`.
- **Outcome**: Created `auth/` flat library (namespace `auth`) with `PasswordRecord` struct and two functions: `hashPassword` (uses `RAND_bytes` for 16-byte salt, `PKCS5_PBKDF2_HMAC`/`EVP_sha256()` for 32-byte hash, throws `std::runtime_error` on OpenSSL failure) and `verifyPassword` (re-derives and compares with `CRYPTO_memcmp`, `noexcept`, returns false on algo mismatch). CMakeLists links `OpenSSL::Crypto` (already found at top level). 7 CPPUnit test cases cover: output shape, correct-password verify, wrong-password reject, salt randomness (two hashes differ but both verify), hash tamper, wrong-iterations mismatch, unsupported algo (no throw). Added `add_subdirectory(auth)` to top-level CMakeLists.txt after `add_subdirectory(config)`. All 17 ctest entries pass (was 16 prior — auth_tests is the new 12th entry).
- **Next Step**: Checkpoint B2 (auth/UserStore with SQLite).

## [2026-06-23 10:00] - Config: ServerConfig/AuthConfig structs + TOML parse (checkpoint A2)

- **Agent**: cpp-spec-coder
- **Task**: Implement milestone M-A checkpoint A2 from 0022.SERVER.md — extend `config` library with `ServerConfig` and `AuthConfig` structs, TOML parsing for optional `[server]` and `[auth]` sections, validation, and CPPUnit tests.
- **Outcome**: Added `ServerConfig` and `AuthConfig` structs to `config/Config.h` (namespace `config`); added `server` and `auth` members to `AppConfig`. Extended `loadConfig` in `Config.cpp` to parse both optional sections using existing toml++ patterns — absent sections keep struct defaults. Validation throws `std::runtime_error` for: `port` out of 1..65535, `max_upload_mb <= 0`, `token_ttl_seconds <= 0`, `pbkdf2_iterations < 1000`, and type mismatches. Added 4 new CPPUnit fixture classes (20 total test cases) to `config/test/ConfigTest.cpp`: backward-compat defaults, fully-populated sections, partial sections, and invalid-value error cases. No new files, no CMakeLists changes. Full build clean; 16/16 test suites pass (100%).
- **Next Step**: Checkpoint A3 (next M-A milestone per 0022.SERVER.md).

## [2026-04-13 09:00] - Large file streaming support (spec 0017)

- **Agent**: cpp-spec-coder
- **Task**: Implement 0017.LARGE_FILES.md — streaming pipeline for files > 256 MB and per-format size limits.
- **Outcome**: Added `ErrorCode::TooLarge`. Added `fileSizeLimits` to `AppConfig` with TOML `[file_size_limits]` parsing (human-readable strings: KB/MB/GB/TB) and compiled defaults. Added `IStreamValidator` abstract interface to `ImageValidator.h`. Created `StreamHasher` (OpenSSL EVP incremental SHA256). Implemented 6 stream validators (each in a separate TU to prevent enum collisions): JPEG (`jpeg_stdio_src`), PNG (file-backed `pngReadCallback`), HEIC (`heif_reader` callbacks), MOV (file-backed `AVIOContext`), NEF (`libraw_open_file`), AAE (first 64 KB read). Added `writeFileFromDiskAsync`/`writeToRootFromDisk` to `FileStorage` for 4 MB chunk streaming writes with rollback. Updated `Imager::addFile` to: (1) stat file, (2) reject with `TooLarge` if over format limit, (3) route to `addFileLarge` if > 256 MB, (4) else existing Blob path unchanged. Implemented `addFileLarge`: parallel hash+validate coroutines (Pass 1), then streaming write (Pass 2). Added `validateOnlyFile(path)` for dry-run with large files. Added `createDefaultStreamValidators()` factory. Updated `CMakeLists.txt` and fixed `TooLarge` case in sample CLI. Added integration tests (`SizeLimitTest`, `StreamingPathTest`) in `LargeFileTest.cpp`. Build clean, 14/14 tests pass.
- **Next Step**: None specified.

## [2026-04-12 10:00] - Verbose/Normal output redesign (spec 0016)

- **Agent**: cpp-spec-coder
- **Task**: Implement 0016.VERBOSE_OUTPUT.md: remove --graph mode, add Verbose display mode with real-time per-slot ANSI rendering, make Normal mode silent, add StageCallback to Imager::addFile.
- **Outcome**: `imager/Types.h` — added `ProcessingStage` enum + `StageCallback` typedef. `imager/Imager.h` — updated `addFile` signature with optional `StageCallback onStage=nullptr`. `imager/Imager.cpp` — refactored `addImage` body into `Impl::addImageImpl(blob, filename, onStage)` with callback invocations at each gauge-guard stage; `addImage` delegates with nullptr; `addFile` invokes `onStage(Reading)` before file read. `imagestore/DisplayMode.h` — replaced `Graph` with `Verbose`. New files: `SlotTracker.h/.cpp` (mutex-protected per-slot stage tracker), `ResultLog.h/.cpp` (thread-safe result appender with TTY/non-TTY ANSI scrolling-region support). `ProgressReporter.h/.cpp` — stripped graph members/rendering, added verbose TTY setup (ANSI scrolling region, cursor hide, 200ms render loop calling `renderVerbose()`), Normal mode now fully silent. `main.cpp` — removed --graph flag, added -v/-q mutual exclusion, wires SlotTracker+ResultLog into ProgressReporter, worker lambda acquires/releases slot with RAII, passes onStage callback to addFile. `CMakeLists.txt` — added ResultLog.cpp + SlotTracker.cpp. Build clean, all 12 tests pass.
- **Next Step**: Task #4 — test verbose and normal output modes.

## [2026-04-11 12:00] - Docs fix, AmbiguousSidecar error code, sidecar rollback doc, whenAll invariant, move createDefaultValidators (3.7/A7-A9, 3.8/C8-C11)

- **Agent**: cpp-spec-coder
- **Task**: Five independent changes: (A7-A9) fix README.md doc inaccuracies; (C8) add AmbiguousSidecar ErrorCode and use it; (C9) document sidecar rollback cascade behaviour; (C10) expand whenAll scheduling invariant comment; (C11) move createDefaultValidators() from header to Validators.cpp.
- **Outcome**: `docs/plan/README.md` corrected (SHA256-only identity, validations/ plural, added HEIC/NEF/MOV/AAE/imagestore/sidecar mentions). `ErrorCode.h` gains `AmbiguousSidecar`. `Imager.cpp` uses `AmbiguousSidecar` for ambiguous-sidecar return and documents that `deleteFile` cascades to `original_name` via FK. `WhenAll.h` comment expanded with UB consequence and caller guidance. `Validators.cpp` created with function body; header retains only declaration; `CMakeLists.txt` updated; `sample/main.cpp` switch extended to cover new error code. Build clean, all 11 tests pass.
- **Next Step**: None specified.

## [2026-04-11 11:30] - Fix fromVector() double-copy (3.4) and enforce freeze() (3.5)

- **Agent**: cpp-spec-coder
- **Task**: Two improvements to `blob/Blob.h`: (1) eliminate the memcpy+extra-allocation in `fromVector()` by adopting the vector's heap storage via a custom deleter; (2) add an `assert(!m_frozen)` guard in `writableData()` to catch post-freeze writes.
- **Outcome**: Replaced `fromVector()` implementation to move the vector onto the heap and wrap its `data()` pointer in a `shared_ptr` with a deleter that `delete`s the owned vector; removed `#include <cstring>`, added `#include <cassert>`; added `assert(!m_frozen && "writableData() called after freeze()")` in `writableData()`. Build clean, all 11 test suites pass.
- **Next Step**: None specified.

## [2026-04-11 10:00] - Wire DB timing metrics (2.1 / C4)

- **Agent**: cpp-spec-coder
- **Task**: Add optional `metrics::Metrics*` to `Database` constructor; record `db_read_duration`/`db_write_duration` in all read/write methods; update `MultiDatabase.cpp` to pass `&m_metrics` to each `Database`.
- **Outcome**: Forward-declared `metrics::Metrics` in `Database.h`; added `metrics::Metrics* = nullptr` ctor param; stored pointer in `Impl`; added `readTimer()`/`writeTimer()` helpers returning `std::optional<metrics::Timer>`; instrumented all write/read methods; linked `database` against `metrics_lib`; `MultiDatabase` passes `&m_metrics` to each `Database` ctor. Build clean.
- **Next Step**: Metrics layer tests (task #10 / B4, B9).

## [2026-04-08 14:00] - Wire blob lifetime metrics (C5) and thread pool metrics (C6)

- **Agent**: cpp-spec-coder
- **Task**: Wire `blobs_alive`/`blob_bytes_alive` gauges into `blob::Blob` and `pool_queue_depth`/`pool_active_threads`/`pool_schedule_latency` into `coro::ThreadPool`; connect both to the `Metrics` instance in `Imager::Impl`.
- **Outcome**: `Blob(size_t, metrics::Metrics* = nullptr)` — custom deleter decrements gauges on free; constructor increments them. `Blob::fromVector` simplified (dropped double-copy via temporary `raw` buffer). `ThreadPool(size_t, metrics::Metrics* = nullptr)` — added `QueueEntry{handle, enqueued}`, `enqueue` increments `pool_queue_depth`, `workerLoop` decrements depth and records `pool_schedule_latency` + `pool_active_threads`. `Imager.cpp`: pool constructed with `&metrics`; `Blob(fileSize, &m_impl->metrics)` in `addFile`. All existing call sites unaffected (default `nullptr`). clang-format pending (Bash unavailable).
- **Next Step**: Run `clang-format` on the three files, then build and ctest.

## [2026-04-11 10:30] - clang-format + build verification (C5, C6)

- **Agent**: cpp-spec-coder
- **Task**: Apply `clang-format` to `blob/Blob.h` and `coro/ThreadPool.h`; verify build.
- **Outcome**: `clang-format -i` applied; full CMake build clean (all targets built, no warnings). C5 and C6 fully complete.
- **Next Step**: Await next task assignment.

## [2026-04-08 08:30] - Config semantic validation (2.4 / C7)

- **Agent**: cpp-spec-coder
- **Task**: Reject configs with duplicate root paths or duplicate database paths across targets; throw `std::runtime_error` with a clear message.
- **Outcome**: Added post-parse validation block in `config/Config.cpp` using two `std::unordered_set<std::string>` to detect duplicates in O(n). Added `<unordered_set>` include. Error messages use colon separator: `"Config: duplicate root path: <path>"` and `"Config: duplicate database path: <path>"`. Build clean (`config_lib` target passes).
- **Next Step**: Config parser tests (task #2 / B1).

## [2026-04-07 11:30] - Phase 0014: imagestore Progress Metrics Display

- **Agent**: cpp-spec-coder
- **Task**: Implement phase 0014 — add `-q`/`--graph` flags and a `ProgressReporter` background-thread class to `imagestore` per `docs/plan/0014.DISPLAY.md`.
- **Outcome**: All implementation tasks completed. New files: `imagestore/Stats.h` (extracted struct in `imagestore` namespace), `imagestore/DisplayMode.h` (enum class), `imagestore/Output.h` (inline `g_outputMutex` + `stderrLine`), `imagestore/ProgressReporter.h` + `ProgressReporter.cpp` (background thread, Normal/Graph/Quiet modes, ANSI cursor hide/show, TTY guard, terminal width via `ioctl`). `main.cpp` updated: removed `ProgressTracker`, uses new headers, `-q`/`--graph` flags with mutual-exclusion validation, `ProgressReporter` wired in. `imagestore/CMakeLists.txt` updated to add `ProgressReporter.cpp`. Build clean, all 8 tests pass.
- **Next Step**: Integration testing of Normal, Quiet, and Graph modes on a live run (task #10, #11).

## [2026-04-07 10:00] - Phase 0013: Runtime Pipeline Progress Tracking

- **Agent**: cpp-spec-coder
- **Task**: Implement phase 0013 — add per-stage counters, byte counters, in-flight gauges, GaugeGuard/SizedGaugeGuard RAII helpers, pipeline progress snapshot table, and `addFile` entry point per `docs/plan/0013.PROGRESS.md`.
- **Outcome**: All 7 implementation steps were already complete in the codebase — `GaugeGuard`/`SizedGaugeGuard` in `metrics/Gauge.h`, new Counter/Gauge/Histogram members in `metrics/Metrics.h`, `snapshot()`/`reset()` updated in `metrics/Metrics.cpp`, pipeline progress table in `metrics/Snapshot.cpp`, full instrumentation in `imager/Imager.cpp` (`addImage` + `addFile`), and `addFile` declaration in `imager/Imager.h`. Build clean, all 8 tests passed (DatabaseTests, jpeg, png, heic, nef, mov, aae, ImagerTests).
- **Next Step**: No further action required for this phase.

## [2026-04-05 18:00] - Fix Include Ordering and Angle-Bracket Violations (M1)

- **Agent**: cpp-spec-coder
- **Task**: Fix include ordering and angle-bracket violations across 15 files in `imager/imager/` per the M1 coding standards remediation task.
- **Outcome**: All cross-module headers converted from quoted to angle-bracket form. Group ordering corrected (own header → project modules with `<>` → stdlib → same-dir private `""`). Files changed: `Imager.h`, `Imager.cpp`, `FileStorage.h`, `FileStorage.cpp`, `MultiDatabase.h`, `MultiDatabase.cpp`, `Hasher.h`, `Validators.h`, `sample/main.cpp`, `JpegValidatorImpl.cpp`, `PngValidatorImpl.cpp`, `HeicValidatorImpl.cpp`, `NefValidatorImpl.cpp`, `MovValidatorImpl.cpp`, `AaeValidatorImpl.cpp`. The 6 `*ValidatorImpl.cpp` files now use the new namespaced paths (`<validations/jpeg/jpeg_validator.h>`, etc.) matching the updated CMakeLists include roots. Verification grep confirms zero remaining quoted cross-module includes in `imager/imager/` (test files excluded from M1 scope). `clang-format` needs to be run on all 15 files (requires Bash permission).
- **Next Step**: Grant Bash permission to run `clang-format -i` on all 15 files and then `cmake --preset default && cmake --build --preset default` to verify the build.

## [2026-04-05 17:00] - Remove Metrics Singleton, Add DI (C3 + H4)

- **Agent**: cpp-spec-coder
- **Task**: Remove `metrics::Metrics::get()` Meyer's singleton and replace with dependency injection. Add explicit move=delete (H4) to `Metrics`, `FileStorage`, `MultiDatabase`, and `Imager`.
- **Outcome**: Singleton fully removed. `Imager::Impl` now owns `metrics::Metrics metrics` as its first member (declared before `pool`/`dbs`/`storage` to satisfy C++ member-init order). `FileStorage` and `MultiDatabase` constructors each accept `metrics::Metrics&` and store it as `m_metrics`. All `metrics::Metrics::get().foo` call sites replaced with `m_metrics.foo` (FileStorage/MultiDatabase) and `m_impl->metrics.foo` (Imager). Lambdas inside `addImage` that needed metrics were updated to thread `metrics::Metrics& m` as an explicit parameter. `blob/Blob.h` and `coro/ThreadPool.h` had `#ifdef IMAGER_METRICS_ENABLED` blocks removed since the singleton they relied on no longer exists. `imager/sample/main.cpp` updated to use new `Imager::metrics()` accessor. `grep -r 'Metrics::get()' --include='*.cpp' --include='*.h'` returns only a comment in `Timer.h`, updated to reflect new usage pattern.
- **Next Step**: Build verification (`cmake --preset default && cmake --build --preset default`), then continue with remaining CODING_FIXES.md items.

## [2026-04-05 15:30] - CLAUDE.md Documentation Fix (C2 + L8)

- **Agent**: cpp-spec-coder
- **Task**: Clarify SQLite as an intentional system dependency (coding standard fix C2) and correct stale project tree (fix L8: remove nonexistent `imager/src/` subdirectory).
- **Outcome**: Three edits to `/home/vibe/src/imager/CLAUDE.md`: deps table SQLite row now says "intentional: no bundled copy"; `database/` tree comment updated to "intentional system dep"; `imager/` tree flattened to remove the `src/` nesting level that never existed on disk. `database/CLAUDE.md` already correct, no change needed.
- **Next Step**: Continue with remaining CODING_FIXES.md items.

## [2026-04-05 14:00] - Codebase Audit Against CODING.md

- **Agent**: cpp-spec-coder
- **Task**: Analyze the entire imager codebase against the coding standards defined in CODING.md and document all violations in CODING_FIXES.md (analysis only, no code changes).
- **Outcome**: Completed full scan of all first-party source files. Found 12 categories of violations spanning formatting, include ordering, singleton usage, bundled library strategy for SQLite, raw resource management in Hasher.cpp and validate_png.cpp, missing -Werror in CMakeLists, static file-local helpers that should be anonymous namespaces, bare catch(...) in non-rollback paths, and graceful CppUnit skip policy not uniformly applied. All findings documented in /home/vibe/src/imager/CODING_FIXES.md.
- **Next Step**: Fix the violations documented in CODING_FIXES.md file-by-file.

## [2026-04-11 10:00] - Replace manual file-read boilerplate with addFile in imagestore

- **Agent**: cpp-spec-coder
- **Task**: Modify imagestore/main.cpp worker lambda to use `img.addFile(capturedPath)` for the non-dry-run path instead of manual stat+read+blob+addImage steps.
- **Outcome**: Replaced the non-dry-run code path with a two-step approach: `fs::file_size` for `stats.totalBytes` accounting (same error handling as before), then `img.addFile(capturedPath)` for the full pipeline. The dry-run path retains the original blob-reading code unchanged. Result-handling switch unchanged. Build clean, all 10 tests pass.
- **Next Step**: None specified.

## [2026-10-31 12:00] - G1: PUT /items + GET /items/{id}

- **Agent**: cpp-spec-coder
- **Task**: Implement checkpoint G1 (0022.SERVER §6.2/§7/§9): authenticated item upload (spool to temp file, `Imager::addFile`) and item lookup.
- **Outcome**: Added `server/ItemRoutes.{h,cpp}` (RAII `TempFile` via mkstemp in `$TMPDIR`; 201/200+`duplicate`; errors via the single-sourced Json.cpp table; size cap = `[server].max_upload_mb` → 413 checked after Crow buffers the body; GET validates 64-lowercase-hex id → 400, unknown → 404). Registered in `App::registerRoutes`. Routes have no `/api/v1` prefix, consistent with existing auth routes. Found Crow 1.2.1.2 has no 422 status line (rewrites to 500), so BrokenFile→422 fails e2e; decision escalated to team lead.
- **Next Step**: Resolve the 422 issue (patch Crow table or remap), then re-run ctest.

## [2026-10-31 12:30] - G1: BrokenFile remapped 422 → 400

- **Agent**: cpp-spec-coder
- **Task**: Resolve Crow's missing 422 status line (user decision: option b, no Crow patch).
- **Outcome**: `BrokenFile` → 400 in `server/Json.cpp` (envelope code unchanged); updated `JsonTest.cpp` assertions, plan 0022 §7 (with note), and docs/testing notes. g1-test asked to update `test_items.sh.in` to 400.
- **Next Step**: g1-test rebuilds and reports full ctest to team-lead.

## [2026-10-31 12:00] - M-G G3 content download + DELETE item
- **Agent**: cpp-spec-coder
- **Task**: `GET /items/{id}/content` (Range/ETag/304) and `DELETE /items/{id}` in `server/ItemRoutes.cpp`.
- **Outcome**: 200 streams via `set_static_file_info_unsafe` (Crow has no Range support); 206 buffers a range clamped to 8 MiB (shorter 206 is legal); 416 with `Content-Range: bytes */size`; malformed/multi-range -> 200; strong ETag `"<id>"`, `If-None-Match` -> 304. DELETE is not admin-only (plan §6.2), 204/404/400.
- **Next Step**: build + ctest, hand build to g3-test.

## [2026-10-31 13:00] - M-G G2 GET /items listing
- **Agent**: cpp-spec-coder
- **Task**: `GET /items` (tags AND / untagged / all, pagination) in `server/ItemRoutes.cpp`.
- **Outcome**: Reuses existing facade (`getImagesByTags`, `getUntaggedImages`, `listImages`; SQL-side LIMIT/OFFSET, no new DB code). Envelope `{items, offset, limit}` per plan §6.2. `offset` 0..2^31-1, `limit` 1..500 default 50; out-of-range/non-numeric -> 400 (no clamping, unlike `/users`). `tags` comma list and/or repeated, deduped (SQL uses COUNT DISTINCT = n); empty element -> 400; `untagged` must be true/false; untagged+tags -> 400. Factored `imageToJson` shared with `GET /items/{id}`.
- **Next Step**: g2-test builds/runs test_list.

## [2026-10-31 14:00] - M-H H1 per-item tag routes
- **Agent**: cpp-spec-coder
- **Task**: `GET/PUT/POST /items/{id}/tags`, `DELETE /items/{id}/tags/{tag}` in new `server/TagRoutes.{h,cpp}`.
- **Outcome**: No new facade calls (setImageTags/tagImage/untagImage/getImageTags suffice; MultiDatabase set/bind/unbind use parallelWriteAll with compensation). POST = read current + union + `setImageTags` (tagImage fails on already-bound and needs existing tag), serialized by a process mutex with PUT/DELETE. Success 200 `{tags}`; DELETE 204; unbound tag -> 404; names validated 1-255 bytes, no commas (400). `isLowerHex64`/`jsonOk` moved to Json.{h,cpp}. Validation precedes item lookup.
- **Next Step**: h1-test runs test_item_tags; H2 global /tags.

## [2026-10-31 12:00] - H2 global tag routes
- **Agent**: cpp-spec-coder (h2-dev)
- **Task**: GET/POST /tags, DELETE /tags/{name}
- **Outcome**: Routes added to TagRoutes.cpp under g_tagMutex. Not admin-only (plan §6.4/§13 restrict only /users). `Imager::createTag` now returns DuplicateFile on a duplicate (409); test added in ImagerTests. `parseUintParam` moved to Json.{h,cpp}. Delete is all-or-nothing via MultiDatabase::deleteTag; unbinding via FK cascade. Build + ctest 28/28 green.
- **Next Step**: h2-test writes test_tags.sh.in

## [2026-10-31 15:00] - M-I I1 admin /users CRUD + last-admin guard
- **Agent**: cpp-spec-coder (i1-dev)
- **Task**: POST/GET/PATCH/DELETE /users[/{login}], last-admin guard, token re-check.
- **Outcome**: New `server/UserRoutes.{h,cpp}` (GET /users moved there; `requireAdmin` now public in AuthRoutes.h; `percentDecode` moved to Json.{h,cpp}). `UserStore` gains `removeGuarded`, `update(UserUpdate)`, `countEnabledAdmins`, `AuthErrorCode::LastAdmin`; guard runs in one `BEGIN IMMEDIATE` transaction under the store mutex (also safe against imageradmin in another process); 9 new CPPUnit tests incl. concurrent demotion. Guard rejection = 409 code `LastAdmin`; duplicate = 409 `Conflict`; unknown = 404 `NotFound`. Validation: login 1..64 [A-Za-z0-9._@-], fullName 1..255, password 8..1024, POST requires all four fields; PATCH rejects empty/unknown/ill-typed. `AuthMiddleware` now re-reads the user per request: deleted/disabled -> 401, isAdmin/fullName taken from DB (immediate demotion). Self-delete/demote allowed unless last admin. Build + ctest 30/30 green.
- **Next Step**: i1-test owns the build; root commits.

## [2026-10-31 12:00] - J1 hardening: validation, headers, /stats, error vocabulary, IP throttle
- **Agent**: cpp-spec-coder
- **Task**: Checkpoint J1 (0022 §6.6, §7, §13)
- **Outcome**: Generic error-code vocabulary in Json.cpp (NotFound/Conflict/Internal…); shared validTagName (UTF-8, no control/NUL/comma) on all tag paths + `?tags=` (incl. raw `%00` check); parsePage (limit ≤ 500) on all listings; 64 KiB JSON body cap (413) and nosniff/no-store headers centrally in AuthMiddleware; GET /stats; Imager `*Checked` listing/count variants (std::expected) so DB failures → 500; Database read paths now throw on step errors (previously silently empty); per-IP LoginThrottle (20) with window decay + pruning; imagerd refuses non-regular / other-readable secret file. Tests: ImagerTest CheckedListingTest, JsonTest (names, tag names, throttle), shell expectations renamed (test_item_tags, test_tags).
- **Next Step**: J2 TLS

## [2026-10-31 16:00] - J2 native TLS
- **Agent**: cpp-spec-coder
- **Task**: Checkpoint J2 (0022 §10).
- **Outcome**: Top-level CMake: `Crow` INTERFACE gets `CROW_ENABLE_SSL` + `OpenSSL::SSL/Crypto`. `App::enableTls()` builds its own `asio::ssl::context` (tls_server, no SSLv2/3, `SSL_CTX_set_min_proto_version(TLS1_2)`), loads cert via `use_certificate_chain_file` (handles single cert and chain), key via `use_PrivateKey_file`, `check_private_key`, then `crow.ssl(ctx)`; Crow's own ssl_file would throw late and can't set min version. Key must be a regular file not S_IROTH. main.cpp calls it before run(); failure -> stderr `imagerd: TLS error: <msg>`, exit 2. Startup log "serving HTTP|HTTPS on bind:port". Build + ctest 31/31 green.
- **Next Step**: j2-test runs test_tls.

## [2026-10-31 17:00] - M-J J4 server documentation
- **Agent**: bookkeeper
- **Task**: Checkpoint J4 (0022 §16): API reference, deployment/ops guide, README/CLAUDE.md status.
- **Outcome**: New `docs/user/API.md` (all 22 method+path routes (19 CROW_ROUTE registrations), auth flow, error code table from `server/Json.cpp`, pagination, validation limits, curl walkthrough, plan deviations) and `docs/user/DEPLOYMENT.md` (build deps, `[server]`/`[auth]` reference, JWT secret, imageradmin bootstrap, signals, native TLS, nginx/Caddy proxy, upload memory, backups, logging, startup-error troubleshooting). Updated `README.md` (Phase 2 status, deps, structure, doc links), `docs/user/README.md` index, and `CLAUDE.md` (structure tree, dependencies, plan list 0016–0023, test list, status). Cross-checked against `CROW_ROUTE` registrations; docs follow the code where it differs from the plan (BrokenFile 400, /stats counts only, no access log, 8 MiB range cap).
- **Next Step**: root verifies and commits; architect may refresh `docs/plan/0022.SERVER.md` status line ("Proposal").

## [2026-10-31 18:00] - Post-0022 fix-up checkpoint (items 1-7)
- **Agent**: cpp-spec-coder
- **Task**: Fix gaps from the J4 audit: imageradmin last-admin guard + shared validation, imagerd startup errors, empty auth db, JWT-secret message, bounded shutdown drain, /auth/password throttle.
- **Outcome**: Removed unguarded UserStore remove/setEnabled/setAdmin (tests use update/removeGuarded); new `auth/Validation.{h,cpp}` used by server and imageradmin; config rejects `[auth].database = ""`; imagerd catches Imager/UserStore/TokenService/run failures (exit 2), distinct no-secret message; signals now consumed by a sigwait watcher thread (Crow's own signal handling cleared) with 30 s drain bound then `_Exit(3)`; /auth/password shares LoginThrottle counters with login (429 + Retry-After). Tests: new auth_validation_tests, config cases, UserStoreTest helpers; adjusted test_auth.sh.in (hunter2→hunter22) and test_cli.sh.in (passwd pw 'pw'→'password1'). Docs: DEPLOYMENT.md, API.md.
- **Next Step**: fx-test finishes test_fixups.sh (DPID lost in `check` subshell) and takes the build.

## [2026-10-31 20:00] - Plan 0012 tidy-up: code items
- **Agent**: cpp-spec-coder (td-dev)
- **Task**: C1 (-Werror), L3 (header splits), L5, plus re-verification of H2/H3/M1/M2/M3/L1/L2/L4/L6.
- **Outcome**: Root CMake `IMAGER_WERROR` (default ON) + central -Wall -Wextra -Wpedantic; toml++/Crow FetchContent `SYSTEM`. database/{File,Pagination,DatabaseException}.h(+.cpp) split out of Database.h; imager/ImageValidator.h split into ValidationResult.h, IValidator.h, IStreamValidator.h (clean cut). Validator C headers namespaced `<fmt>_detail` (L2). L1 anonymous namespaces, L4 constant renames, L5 specific catches, L6 comment, Imager.cpp self-include. g++ -Werror fix in server/ItemRoutes.cpp. clang build + g++ build warning-free; 37/37 tests green.
- **Next Step**: td-test re-verifies full suite on both compilers; td-docs updates plan 0012 and docs.

## [2026-10-31 22:00] - Streaming step S1/S2: bounded ingest memory, dry-run via library
- **Agent**: cpp-spec-coder (st-dev)
- **Task**: S1 make ingest memory bounded for all file sizes; S2 imagestore dry-run uses `Imager::validateOnlyFile`.
- **Outcome**: Measured first (300 padded MOVs ~1.4 KB; 8 MOVs 20-250 MB, 718 MB total; default -j). Before: small 150 files/s, peak RSS 49 MiB; mid 718 MB/s, peak RSS 744 MiB. Everything-streamed experiment: small 100 files/s (-33%), RSS 79 MiB; mid same speed, RSS 76 MiB. Decision (approved): `STREAMING_THRESHOLD` 256 MB -> 8 MB; <= 8 MB Blob fast path, above streams. `.aae` never streams (addFileLarge has no sidecar logic): `.aae` > 8 MB is rejected `TooLarge` in addFile/validateOnlyFile (deliberate; default AAE limit is 1 MB, only a raised user limit can reach it). Removed addFileLarge's Blob fallback for formats without a stream validator (now `UnsupportedFormat`). `validateOnlyFile` gained an optional `StageCallback` (Reading/Validating, or Hashing when streamed). imagestore dry-run now stats then calls `validateOnlyFile(path, "", onStage)`; its open/read error text now comes from the library ("Cannot open: <path>"). After: small 150 files/s, RSS 49 MiB; mid 718 MB/s, RSS 75 MiB. clang and g++ builds warning-free. ctest 39/40: ImagerTests fails 3 cases in st-test's new StreamingEquivalenceTest (empty id on DuplicateFile from addFile, Hashing stage not reported on the Blob path with a validator, HEIC truncated-half accepted by the Blob validator) - all pre-existing behaviour, not caused by this change.
- **Next Step**: st-test decides the three test expectations; st-docs updates docs.

## [2026-10-31 23:30] - Streaming step: HEIC and NEF stream validator fixes
- **Agent**: cpp-spec-coder (st-dev)
- **Task**: Fix stream validators found weaker/broken by st-test's stream-vs-Blob equivalence tests (HEIC, NEF), since files > 8 MB now take the stream path.
- **Outcome**: HEIC: `heifWaitForFileSize` always returned size_reached, so libheif never saw EOF and rejected valid files; the reader userdata is now {FILE*, size} and the callback returns size_beyond_eof past EOF. NEF: not a post-open check — `nef_detail::validateNef` has no check beyond TIFF magic + libraw_open_buffer + libraw_unpack. The difference is LibRaw's datastream: LibRaw_buffer_datastream clamps seeks to [0,size]; LibRaw_file_datastream does not, so a corrupt IFD0 offset (valid.nef byte 4 XOR 0xFF) was recovered and accepted on the file path (make Nikon D40, unpack OK) but rejected on the buffer path. NEF stream validator now reads through a custom LibRaw_abstract_datastream (ClampedFileStream) with buffer semantics (clamped seeks, eof = tell>=size), still chunk-read from disk, and mirrors validateNef's steps and messages (TIFF magic, open, unpack). clang: 40/40 pass; g++ warning-free, key suites pass.
- **Next Step**: st-test owns the build again; consider a shared stream/buffer helper if the validators drift.

## [2026-10-31 12:00] - Server metrics (GET /stats admin extension, GET /metrics)
- **Agent**: m4-dev
- **Task**: Add request metrics to imagerd using the metrics:: library; expose via /stats (admin) and Prometheus /metrics.
- **Outcome**: New server/ServerMetrics.{h,cpp}; hooks in AuthMiddleware (in-flight, record), Upload.cpp reject path and spool bytes; App.cpp routes. clang++ and g++ clean, 40/40 tests pass.
- **Next Step**: m4-test adds tests, m4-docs documents API.

## [2026-10-31 22:00] - Structured (JSON) access log + request ids
- **Agent**: l5-dev
- **Task**: `[server].access_log_format = "text"|"json"`, JSON lines, `X-Request-Id` (inbound validated or generated, echoed on every response incl. header-filter rejects).
- **Outcome**: AccessLog.{h,cpp} (formatJson, parseFormat, validRequestId, generateRequestId, ensureRequestId), hooks in AuthMiddleware/Upload.cpp/App.cpp, config key validated in Config.cpp. Route template reuses ServerMetrics::classify/routeTemplate. Text format unchanged (8 fields, no id). Crow's own error log left as is. clang++ and g++ clean, 41/41 existing tests pass.
- **Next Step**: l5-test adds tests; l5-docs documents.

## [2026-10-31 23:00] - client_ip filled for unmatched routes (Crow patch)
- **Agent**: l5-dev
- **Task**: Requests to unmatched paths logged an empty client IP.
- **Outcome**: Root cause: Crow `handle_url()` completes unmatched-route 404s at URL-parse time, before `handle_header()` sets `remote_ip_address`. Added one line to third_party/crow/crow-body-sink.patch setting it in `handle_url()`; mirrored into build/ and build-gcc/ crow-src (patch round-trip verified on a copy). Also: `bytes` in JSON is always numeric.
- **Next Step**: l5-test rebuilds and re-runs.

## [2026-10-31 23:30] - Crow remote-ip patch split out (supersedes edit to crow-body-sink.patch)
- **Agent**: l5-dev
- **Task**: Fill client IP for unmatched-route requests without invalidating existing patched Crow trees.
- **Outcome**: crow-body-sink.patch restored to its original content; new third_party/crow/crow-remote-ip.patch (one line in handle_url()); apply_patch.cmake now takes PATCH_FILES ("|"-separated) with per-patch reverse-check-then-apply; CMakeLists.txt passes both. Verified in a scratch fresh configure (both applied) and by removing the line and re-configuring (re-applied). Scratch dirs deleted.
- **Next Step**: l5-test re-configures and rebuilds build/; l5-docs documents the unmatched-route limits.

## [2026-11-02 21:40] - fx2-dev: HEIC strict decoding, duplicate id, MemoryReporter stop
- **Agent**: fx2-dev
- **Task**: F1 weak HEIC validation, F2 empty id on DuplicateFile, F3 --memory-report shutdown lag.
- **Outcome**: F1: probe showed libheif returns Ok for truncated files (only decoding warnings, full dimensions); strict_decoding=1 rejects every truncation 5-99% and passes intact fixture plus generated plain/alpha/10-bit/grid HEICs (all truncations rejected). Applied in heic_validator.cpp and HeicStreamValidatorImpl.cpp. F2: all addFile/addImage DuplicateFile results (incl. ConstraintViolation race paths) carry id; removed server message-tail workaround and ID_LEN. imagestore DUP output unchanged (no id shown). F3: MemoryReporter uses mutex+condition_variable wait_for with predicate; stop() wakes immediately; output unchanged. clang and g++ clean (-Werror), 43/43 tests pass.
- **Next Step**: fx2-test rebuilds and verifies; fx2-docs updates docs.

## [2026-11-04 21:00] - sd-dev: graceful shutdown drain
- **Agent**: sd-dev
- **Task**: On SIGINT/SIGTERM let in-flight requests (incl. uploads still receiving their body) finish instead of cutting them off.
- **Outcome**: New third_party/crow/crow-stop-accepting.patch (App::stop_accepting() closes the acceptor on the main io_context; App::draining(); Connection::complete_request sets `Connection: close` + closes while draining), third patch in PATCH_FILES, idempotent with the other two (the new `draining_` member sits away from crow-body-sink.patch's hunk context so its reverse-check still succeeds). New server/Drain.h (DrainGate: atomic in-flight count + draining flag + cv). Header filter creates a per-request RequestState (DrainGate::Token + optional Spool) in request::user_data: counted from headers complete until Crow resets/destroys the request (parser_.clear() after the response, or connection destruction on disconnect). Draining: new requests get 503 `ServiceUnavailable` + Retry-After: drain_timeout_s + Connection: close (so does /health). main.cpp watcher: beginDrain() -> waitDrained(deadline) -> stop() -> wait for run() return; deadline passed -> removeAllSpools + _Exit(3). clang++ and g++ clean; suite passes except test_fixups "drain-ul" cut-off assertions (old behaviour).
- **Next Step**: sd-test updates test_fixups/test_loose_ends expectations and adds drain tests; sd-docs updates DEPLOYMENT.md / API.md.

## [2026-11-08 14:00] - ae-dev: AAE sidecar storage collision fix
- **Agent**: ae-dev
- **Task**: Several distinct AAEs for one parent shared `<parentId>.aae` and overwrote each other (review M2).
- **Outcome**: Probe confirmed (a) second AAE overwrites the first's bytes and (c) several orphans relocate onto one name; direct sidecar delete leaked the file (deleted by own id, not storage_id). User chose option (i) keep all. Paired/relocated sidecars now use storageId `<parentId>_<aaeId>` (Impl::sidecarStorageId; same parent shard, `_` since storage appends `.ext`). Legacy rows keep `storage_id = <parentId>`: storage_id is persisted per row and all read/delete paths use it, so no migration. New Database/MultiDatabase::countCompanionsByStorageId; Impl::deleteSidecarFileIfUnshared guards direct delete and cascade (file kept while another companion row uses it). Direct sidecar delete now uses companion.storageId. ConstraintViolation branch no longer deletes the file unless the existing row demonstrably uses a different storage id. Both orphan-relocation sites (addImageImpl, streaming path) updated. Updated two tests asserting old naming (ImagerTest testSidecarPathUsesParentHash, MultiTargetTest testSidecarStoredInBothRoots). clang and g++ clean (-Werror); ctest 46/46 (45 + ae-test's server_aae_sidecars_test).
- **Next Step**: ae-test adds integrity/legacy tests; ae-docs updates docs.

## [2026-12-03 14:00] - Plan 0023 step 1: transcode/ negotiation core
- **Agent**: cpp-spec-coder (t1-dev)
- **Task**: Create `transcode/` library (namespace `transcode`): enums, `Rendition`, `Accept` parser, `negotiate()` per §5.2, MIME helpers, minimal CTest target. No server change.
- **Outcome**: `transcode_lib` (Accept, Mime, Negotiation, Parse, Source + `types/`), `transcode_tests` sanity suite passes; clang and g++ warning-free. Decisions where spec was silent: empty/all-malformed Accept = `*/*`; RFC specificity matching (exact > type/* > */*, first range of best rank wins); invalid q skips the range; Accept capped at 8192 bytes / 32 ranges, no allocation; `varyAccept == (format==auto)` for every outcome; non-image kinds (incl. unknown ext) handled before format rules; ext lookup case-insensitive with optional dot.
- **Next Step**: hand build to t1-test for the spec-driven suite; step 2 (pixel primitives).

## [2026-12-03 16:00] - Plan 0023 step 2: pixel primitives
- **Agent**: cpp-spec-coder (t2-dev)
- **Task**: Add `Image`, streaming `Resampler` (integer box + Lanczos-3), `Orientation` transforms and `Exif` orientation reader to `transcode/`; no codecs, no server change.
- **Outcome**: New files in `transcode/`: Image, PixelException, Geometry (`targetSize`, `boxFactor`), Resampler, Orient (`applyOrientation`), Exif, and `types/` (PixelFormat, Extent, Orientation, ResampleStatus, PixelErrorCode). Construction errors throw `PixelException`; streaming outcomes (cancel, too many/few rows, null row) are `ResampleStatus` codes. Box averages and the horizontally filtered rows stay float (no 8-bit rounding between stages); the vertical pass uses a ring buffer of the rows in the filter window, so memory is the output plus O(k x width). RGBA is premultiplied in float and unpremultiplied with round-to-nearest, with RGB = 0 where the rounded alpha is 0. Lanczos windows are clipped at the borders and renormalised. Exif: input truncated to 64 KiB; IFD0 table must fit; tag must be SHORT, count 1, value 1..8; the next-IFD link is never followed. clang build warning-free, g++ -fsyntax-only -Werror clean, `transcode_tests` passes.
- **Next Step**: t2-test runs the spec-driven suite; the lead runs the full ctest and commits.

## [2026-12-03 18:00] - Plan 0023 step 3: JPEG and PNG codecs
- **Agent**: cpp-spec-coder (t3-dev)
- **Task**: JPEG/PNG probe, memory estimate, streaming decoders, in-memory encoders in `transcode/`; no pipeline, no server change.
- **Outcome**: New `JpegCodec`/`PngCodec` (one TU per library), `CodecException`, `MemoryEstimate`, and `types/` (ProbeResult, DecodeResult, EncodeResult, JpegScale, CodecErrorCode); `Resampler` gained `srcWidth()/srcHeight()/format()` so decoders verify the sink. libjpeg DCT scale chosen by `chooseJpegScale` (ceil(dim*n/8), verified equal to `jpeg_calc_output_dimensions` on libjpeg-turbo 2.1.5, which supports all N/8); decoders check the sink against the library's output size. setjmp stages own no destructible objects (state lives in Reader/Writer). libjpeg data-integrity warnings are fatal as in the validator. CMYK/YCCK naive RGB with Adobe inversion, ICC dropped. PNG: transforms per spec, Adam7 into a whole-image buffer, user limits raised to 2^31-1 so the pipeline's pixel cap applies. PNG encode keeps an ICC profile only if the output reads back with it (libpng validates on read, not write); otherwise `iccDropped`. JPEG ICC dropped only when larger than 255 APP2 chunks. clang build warning-free; g++ -O2 -Werror -Wclobbered clean; `transcode_tests` pass.
- **Next Step**: t3-test spec suite; step 4 HEIC/NEF.

## [2026-12-03 19:00] - Plan 0023 step 3: cancellation in the expensive decode phases
- **Agent**: cpp-spec-coder (t3-dev)
- **Task**: Cooperative cancellation for progressive JPEG `jpeg_start_decompress` and the Adam7 read.
- **Outcome**: `Resampler::pollCancel()` (public, sticky). JPEG installs a libjpeg `progress_monitor` that polls it and longjmps through the error manager with a `cancelled` flag; `decodeJpeg` reports `DecodeResult::status == Cancelled` instead of throwing. PNG polls once per row in every Adam7 pass. The cancel check is now polled twice per JPEG row (progress hook and pushRow).
- **Next Step**: t3-test adds cancel tests; lead runs the full ctest.

## [2026-12-03 21:00] - Plan 0023 step 4: HEIC and NEF decoders
- **Agent**: cpp-spec-coder (t4-dev)
- **Task**: `HeicDecoder` and `NefDecoder` (one TU per library) with probe, pure source selection, memory estimate and streaming decode; no pipeline, no server change.
- **Outcome**: Two phases: `probeHeic`/`probeNef` (headers only) + pure `selectHeicSource`/`selectNefSource` (smallest qualifying candidate, aspect within 1 %, NEF Full needs a preview >= 90 % of the raw size) then `decodeHeic`/`decodeNef(path, selection, DecodeLimits, cancel, SinkFactory)`. A `Resampler::CancelCheck` parameter was added to the decode calls (the sink does not exist before the decoded size is known, so pre-decode and LibRaw-progress polling cannot use it). HEIC: libheif applies transformations, 1 decoding thread, security limits from `DecodeLimits`, ICC from the decoded item (thumbnail falls back to the primary), nclx P3/BT.2020 sets `wideGamutUntagged`. NEF: preview via `unpack_thumb_ex` + new `probeJpeg`/`decodeJpeg` memory-span overloads, DCT scale chosen in the selection (`NefSelection.scaleNum`); HalfSize/Full via LibRaw (`user_flip=-1`, sRGB, 8 bit, `dcraw_make_mem_image`, progress callback cancel). Findings: LibRaw's half-size output rounds down (3039 -> 1519), so the HalfSize rule uses floor(rawLong/2); `libraw_adjust_sizes_info_only` is used only by the probe (it advances LibRaw's progress state, so it must not precede `unpack`). `DecodeResult.path` (`DecodePath`) is set for JPEG/PNG too; `CodecErrorCode::TooLarge` added; `aspectWithinOnePercent`/`longEdge` added to Geometry. clang build warning-free, g++ -O2 -fsyntax-only -Werror clean for the touched TUs, `transcode_tests` pass (fixture smoke tests in `DecoderSanityTest`).
- **Next Step**: t4-test comprehensive suite and mutation check; lead runs the full ctest and commits.

## [2026-12-03 22:00] - Plan 0023 step 4: HEIC strict decoding (lead ruling)
- **Agent**: cpp-spec-coder (t4-dev)
- **Task**: Make `decodeHeic` strict like the ingest validator.
- **Outcome**: `strict_decoding = 1`; any libheif decoding warning on the decoded image is `CodecException(Corrupt)`. A damaged thumbnail (the validator only decodes the primary) also throws Corrupt, so the pipeline may retry with the primary. Also exposed `orientationFromFlip(int)` in `NefDecoder.h`. Not yet built (t4-test owns the build).
- **Next Step**: t4-test rebuilds and tests truncated HEIC -> Corrupt.

## [2026-12-03 23:30] - Plan 0023 step 5: Pipeline, measurement and calibration
- **Agent**: cpp-spec-coder (t5-dev)
- **Task**: `Pipeline` (two-phase plan/run), measurement tools, calibration of the `MemoryEstimate` constants, DEPLOYMENT.md "Rendition memory".
- **Outcome**: `planRendition` (headers only: probe, 64-bit pixel cap, selection, estimate, budget check; `TooLarge` over either) and `runRendition` (decode -> resample to the target computed from the actual decoded size -> `applyOrientation` -> encode with the preset, ICC passed through; Cancelled is a status; PixelException/bad_alloc become `CodecException`). A Corrupt HEIC thumbnail / NEF preview retries once on `heicFallbackSelection()` / `nefFallbackSelection()` (estimate re-checked against the budget, `fellBack`). Library limits = min(estimate x 1.25 + 8 MiB, budget). `transcode/tools/`: `transcode_genfixtures` (24 MP JPEG baseline/progressive, 24 MP RGB PNG, 12 MP Adam7 RGBA PNG, 12/48 MP HEIC) and `transcode_measure` (plan+run, RSS growth, ms, thread sampler; `--force-nef`). Calibration from the measurements: HEIC 6 -> 9 B/px (8 -> 11 with alpha; the 48 MP preview and the real 12 MP thumbnail case exceeded the old estimate), NEF full demosaic 13 -> 14 B/raw px, Adam7 PNG image +12.5 %. Every measured case now has estimate >= measured; findings: LibRaw spawns one OpenMP thread per core (9 -> 3 with `OMP_NUM_THREADS=2`, same speed), a tiled (grid) HEIC starts about one thread per tile (51 for `valid.heic`) despite `max_decoding_threads=1`. 45 MP NEF figures are extrapolated from the D40.
- **Next Step**: t5-test builds and tests the pipeline; team lead folds the table into plan §8.1 and runs the full ctest.

## [2026-12-04 10:00] - Plan 0023 step 6: DerivativeCache, Admission, TranscodeService, [transcode] config
- **Agent**: cpp-spec-coder (t6-dev)
- **Task**: Cache, admission, service (single-flight, negative cache, eager thumbnails, metrics, shutdown) and `[transcode]`/`[auth].media_url_ttl_s` config; no server wiring.
- **Outcome**: New in `transcode/`: `DerivativeCache` (r1 layout, lstat/regular-file hit, tmp+fdatasync+rename publish, 24 h mtime refresh via utimensat with the injected clock, running byte total from a background startup scan, eviction to 90 % when over the cap and every `sweepInterval`, startup sweep of `tmp/` (snapshot taken in the constructor so new files are never deleted) and old `r*` trees, purge, write/sync/rename fault seams), `Admission` (strict FIFO, `maxWaiting`, `tryAcquire` for background work, RAII `Ticket`), `NegativeCache` (4096-entry LRU, TTL from insert, injected clock), `TranscodeService` (pimpl; plan/run seams; leader rechecks cache and negative cache after registering its flight; eager worker registers its flight only after `tryAcquire` succeeds; Cancelled = shutdown -> ShuttingDown, else job timeout -> Failed, negative-cached; OpenFailed is not negative-cached). `config/`: `TranscodeConfig` in `AppConfig` (types/ranges in `loadConfig`), `validateTranscode()` for the daemon-only filesystem/thread checks (kept out of `loadConfig` because offline tools load the same file), `[auth].media_url_ttl_s`. DEPLOYMENT.md documents the keys. Clang build warning-free; `transcode_tests` (incl. `ServiceSanityTest`) and `config_tests` pass.
- **Next Step**: t6-test comprehensive tests and mutation checks; team lead runs the full ctest; step 7 wires the service into the server (call `validateTranscode` after `loadConfig`, map `snapshot()` to metrics).

## [2026-12-04 12:30] - Plan 0023 step 7: server wiring (content negotiation, capabilities, metrics, drain)
- **Agent**: cpp-spec-coder (t7-dev)
- **Task**: Wire `TranscodeService` into `imagerd`: negotiation on `GET/HEAD /items/{id}/content`, derivative serving, purge on delete, eager thumbnails after new uploads, `GET /capabilities`, `/stats` and `/metrics` sections, drain/shutdown hooks, startup checks, docs.
- **Outcome**: `main` calls `validateTranscode` after `loadConfig` (config error, exit 2) and constructs `App` in a try (cache directory failure: `imagerd: transcode error:`, exit 2). `App` owns `std::optional<TranscodeService>`, declared before `m_crow`; `beginDrain()` calls `beginShutdown()`, `shutdownTranscode(deadline)` runs after `run()` returns. `ItemRoutes.cpp`: one `serveFile(req, Payload{path|bytes}, Meta)` with the existing Range/206/416 logic, shared by originals, cached derivatives and in-memory derivatives; `If-None-Match` for a derivative is evaluated before `service.get` (ETag `"<id>.<size>.<jpg|png>.r1"`); `Cache-Control` is now `private, max-age=31536000, immutable`; 400/406/415 use the envelope (`NotAcceptable` added to `Json`), `Vary: Accept` when negotiation consulted `Accept`; Busy/ShuttingDown 503 + `Retry-After: 2`, TooLarge 413, Failed 500 (service message only in the log). `RenditionContext` (service, config, metrics) is passed to `registerItemRoutes`. `ServerMetrics`: `/capabilities` route, `phto_transcode_duration_seconds{source,size}` (Generated only), `transcodeJson`, and the §10 families in `prometheusText` (always emitted, zero when disabled). Existing tests: `server_content_test` gains an exact Cache-Control check and `server_hardening_test` expects the new value; the other server tests pass unchanged. Manual smoke test with real HEIC/NEF fixtures (enabled and disabled) matched the spec.
- **Next Step**: t7-test writes `server_transcode_test` (ports 20420-20439) with the image probe helper; team lead runs the full ctest.

## [2026-12-04 15:00] - Plan 0023 step 9: signed media URLs
- **Agent**: cpp-spec-coder (t9-dev)
- **Task**: `auth::MediaUrlSigner`, media-URL authentication on `GET`/`HEAD /items/{id}/content`, `mediaUrls=true` minting on `GET /items` and `GET /items/{id}`, `/capabilities`, metrics, docs.
- **Outcome**: `auth/MediaUrlSigner` (HMAC-SHA256 key from `jwtSecret` + "phto media url v1"; sig = base64url of 16 bytes over `content\nid\nlogin\nexp\ngeneration\ncredentialTag`; `CRYPTO_memcmp`; `exp = floor(now/bucket)*bucket + ttl`, bucket `max(1, min(21600, ttl/4))`; valid iff `now < exp <= now + ttl + bucket`; ttl 0 disables). `UserStore::credentialTag(login)` (8 bytes hex of SHA-256 over the stored password record) revokes URLs on password change; `User::createdAt` is the generation (recreated users). `server/MediaUrl.*`: `authenticateMediaUrl` (only GET/HEAD, route `/items/<64 lowercase hex>/content`, no Authorization header at all, u/exp/sig each exactly once, exp plain decimal without leading zero, no `%00`), `MediaUrlMinter` (user lookup once per request), `parseMediaUrlsParam` (`true`/`false`, else 400). `AuthMiddleware::before_handle` falls back to it only after the Bearer check found nothing; claims carry `viaMediaUrl`, are context-only for that one route, so no other handler sees them. Content responses via media URL get `Referrer-Policy: no-referrer`. `/capabilities` reports `mediaUrls {enabled, ttlSeconds}`. Metrics: separate family `phto_media_url_auth_total{result=ok|expired|invalid|disabled_user}` and `/stats` `server.media_url_auth_total`. The access log already logs `req.url` (no query) and Crow's per-request logs are off, so nothing to strip. `App`/`registerItemRoutes` gained the signer/context parameters. Docs: API.md (flow, lifetime, revocation, precedence, srcset), DEPLOYMENT.md (ttl, nginx/Caddy log hygiene), metrics.md. Existing test change: `server_metrics_test` server-key list gains `media_url_auth_total`. Build warning-free; auth tests, server_auth/authz/items/content/transcode/access_log_json/metrics tests pass.
- **Next Step**: t9-test adds signer unit tests and `server_media_urls_test`; team lead runs the full ctest.

## [2026-12-04 17:00] - Plan 0023 step 10: library warm-up
- **Agent**: cpp-spec-coder (t10-dev)
- **Task**: Admin-triggered server-side warm-up of an existing library through the eager worker (plan 0023 §16.4), API, metrics, docs.
- **Outcome**: `TranscodeService`: worker generalised to carry preset and origin (upload vs warm); `enqueueWarm(id,path,source,preset,cancel)` blocks while the queue is at least half full (`max(1, capacity/2)`, so uploads keep headroom), returns `Queued`/`Skipped` (bad id, Full, non-image, already cached or negative-cached)/`Cancelled`; `cancelWarm()` drops queued warm jobs and bumps an epoch so a job stuck in the admission retry loop is dropped too; `waitWarmIdle()`; per-origin outcome counters (generated/failed/skipped/dropped) in `TranscodeMetrics`; `beginShutdown()` counts dropped warm jobs separately from `eagerDropped`. The worker thread now always starts (`eager_thumbnails=false` only stops `enqueueEager`). `server/WarmUp` (one thread, pages of 200 via `listImagesChecked`, `getImagePath` + `sourceFormatFromExtension`, states idle/running/done/cancelled/failed/disabled; counters are deltas of the service's warm counters, frozen at the end of a run; `cancel()` blocks until the run ended, `requestStop()`/`shutdown(deadline)` for the drain) and `server/WarmRoutes` (`POST|GET|DELETE /derivatives/warm`, admin only; `full`/junk/repeated size and encoded NUL are 400; running -> 409 with the status body plus the error envelope; disabled -> 409 "transcoding is disabled"). `App` owns `std::optional<WarmUp>`, `beginDrain` cancels it, `shutdownTranscode` joins it before the service; `/stats` `transcode.warm`, `transcode.{eager,warm}_*` counters; Prometheus `phto_transcode_warm_running`, `_warm_generated_total`, `_warm_failed_total`; route `/derivatives/warm` in `ServerMetrics::ROUTES`. Docs: API.md, DEPLOYMENT.md ("Warming an existing library"), metrics.md, plan 0023 §8.3/§12. Build is warning-free; `transcode_tests`, `server_transcode_test`, `server_metrics_test`, `server_media_url_test`, `server_drain_test` pass unchanged.
- **Next Step**: t10-test writes the service unit tests and `server_warm_test` (ports 20460-20479); team lead runs the full ctest.

## [2026-12-04 18:00] - PNG validators: decode every Adam7 pass
- **Agent**: cpp-spec-coder (developer)
- **Task**: Both PNG ingest validators (`validations/png/validate_png.cpp`, `imager/PngStreamValidatorImpl.cpp`) read only `height` rows of an interlaced PNG, so damage in later Adam7 passes passed ingest and `png_read_end` warned "IDAT: Too much image data".
- **Outcome**: Both call `png_set_interlace_handling()` after `png_read_info` and read `passes × height` rows with the same single row buffer (no full-image allocation; stream validator stays row-streaming; setjmp discipline unchanged: only trivial locals added after it). `/tmp/soakx/p12a.png` and `p3at.png` now validate with no libpng warning; truncating the last pass is INVALID. Warning policy left unchanged (reasoning reported to team-lead). Build warning-free; `test_validate_png`, other validator tests and `ImagerTests` pass.
- **Next Step**: png-test adds regression tests (blob/stream equivalence incl. interlaced truncation).

## [2026-12-04 19:00] - PNG Adam7 mutation checks
- **Agent**: cpp-spec-coder (developer)
- **Task**: Apply and restore mutants for png-test: (a) no interlace handling in both validators, (b) interlace call kept but one pass read, (c) fix in blob validator only, (d) fix in stream validator only.
- **Outcome**: All four mutants were caught by `test_validate_png` and `PngAdam7Tests`. The originals were restored byte-for-byte from backups after each one, with no MUTATION tags left, and both files were touched. A comment explaining why libpng warnings stay non-fatal was added to both validators.
- **Next Step**: png-test does the final clean rebuild; team lead runs the full ctest.
