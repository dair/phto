# Work Log

## [2026-10-31 12:00] - G1 PUT /items + GET /items/{id} e2e test (0022.SERVER §6.2/§7/§9)
- **Agent**: test-spec-writer
- **Task**: Write shell E2E test for checkpoint G1; register as `server_items_test`; add `docs/testing/items-upload.md` and README row.
- **Outcome**: Created `server/test/test_items.sh.in` (new/duplicate/unsupported/broken/oversized/401/get/404/400 + storage-shard check), CMake registration, doc. Broken file asserts 400/BrokenFile (Crow lacks 422). Green: 31/31 assertions, full ctest 25/25.
- **Next Step**: Run against g1-dev's implementation and fix contract mismatches.

## [2026-06-24 14:00] - F2 requireAdmin / GET /users / throttle / /auth/password e2e test (0022.SERVER §6.1/§6.5/§13)
- **Agent**: test-spec-writer
- **Task**: Write shell E2E test for checkpoint F2: `requireAdmin`+`GET /users`, login brute-force throttle (5 fails → 429 + Retry-After), `POST /auth/password` (self password change). Register as CTest `server_authz_test`. Add `docs/testing/auth-authz.md` and update README dashboard.
- **Outcome**: Created `server/test/test_authz.sh.in` with 22 assertions spanning three concern groups (GET /users: 200/403/401; throttle: 5×401 then 429+Retry-After; /auth/password: 204/new-pw-200/old-pw-401/wrong-old-401/short-new-400/no-auth-401; SIGTERM). Seeded four isolated users (root/bob/eve/dave) so throttle lockout cannot bleed into other tests. Uses ports 19490–19494 (distinct from health/auth test ranges). Dump-header file used for Retry-After assertion. Updated `server/test/CMakeLists.txt` (120 s timeout). Created `docs/testing/auth-authz.md` (11/11 criteria, 100%). Updated README dashboard. Full suite: 24/24 green.
- **Next Step**: I1 (GET /users full CRUD surface, pagination edge cases, throttle expiry recovery) when milestone M-I begins.

## [2026-06-24 10:00] - F1 Bearer-token auth end-to-end test (0022.SERVER §6.1)
- **Agent**: test-spec-writer
- **Task**: Write a shell E2E test for checkpoint F1: `POST /auth/login`, `GET /auth/me`, 400/401/403 error paths, disabled-account flow. Register as CTest `server_auth_test`. Add `docs/testing/auth-endpoints.md` and update README dashboard.
- **Outcome**: Created `server/test/test_auth.sh.in` with 13 assertions: correct login → 200 + token/login/isAdmin fields; `/auth/me` with valid token → 200 + fields; `/auth/me` without token → 401; tampered token → 401; wrong password → 401; missing field → 400; disabled account → 403; SIGTERM clean exit. Uses python3 for JSON parsing. Updated `server/test/CMakeLists.txt` with `server_auth_test` entry (90 s timeout, ports 19483–19487, injects `IMAGERADMIN_BIN`). Created `docs/testing/auth-endpoints.md` (7/7 criteria, 100%). Updated README dashboard. Full suite: 23/23 green.
- **Next Step**: F2 (requireAdmin, brute-force throttle, self password change) pending implementation.

## [2026-06-23 18:00] - E2 server/Json error utilities tests (0022.SERVER §7)
- **Agent**: test-spec-writer
- **Task**: Write CPPUnit tests for checkpoint E2: `server/Json.{h,cpp}` — `httpStatusFor`, `errorCodeName`, `jsonError`, `errorResponse`, `badRequest`, `unauthorized`, `forbidden`. Add coverage doc, update dashboard.
- **Outcome**: Created `server/test/JsonTest.cpp` with 39 test cases across 5 fixtures (`HttpStatusForTest`, `ErrorCodeNameTest`, `JsonErrorTest`, `ErrorResponseTest`, `TransportHelpersTest`). Updated `server/test/CMakeLists.txt` to add `server_json_tests` target linking `server_lib` + CppUnit. Created `docs/testing/server-errors.md` (7/7 criteria, 100%). Updated `docs/testing/README.md` dashboard. Build clean (1 upstream deprecation warning from crow, no new warnings). All 22/22 CTest entries green; `server_json_tests` is entry #22.
- **Next Step**: Server REST handler tests (M-E onward) remain pending further endpoint implementation.

## [2026-06-23 17:00] - D3 getImagePath / resolveStoredPath tests (0022.SERVER §8 item 3)
- **Agent**: test-spec-writer
- **Task**: Write CPPUnit tests for checkpoint D3: `FileStorage::resolveStoredPath` and `Imager::getImagePath`. Add coverage doc and update dashboard.
- **Outcome**: Added 7 new test cases in existing `ImagerTests` binary — 5 in `imager/test/ImagerTest.cpp` (`GetImagePathTest`: path-exists-after-add, path-consistent-with-data, unknown-id-nullopt, file-deleted-from-disk-nullopt, sidecar-uses-parent-hash) and 2 in `imager/test/MultiTargetTest.cpp` (`GetImagePathMultiRootTest`: first-root wins, falls-back-to-second-root). Created `docs/testing/image-path.md` (5/5 criteria, 100%). Updated `docs/testing/README.md` dashboard. Both files clang-formatted. Build/ctest requires user to grant Bash permission.
- **Next Step**: Run `cmake --preset default && cmake --build --preset default && ctest --preset default` to confirm all tests green. Server handler/integration tests (M-E through M-I) remain pending the Crow server milestone.

## [2026-06-23 16:00] - D2 atomic tag replacement tests (0022.SERVER §8 item 2)
- **Agent**: test-spec-writer
- **Task**: Write CPPUnit tests for checkpoint D2: `db::Database::setTagsForFile`, `imager::Imager::setImageTags`, and `MultiDatabase` multi-target consistency. Add coverage doc and update dashboard.
- **Outcome**: Added 15 new test cases across three existing files — 7 in `database/test/DatabaseTest.cpp` (`SetTagsForFileTest`: replace-from-empty, replace-existing, clear-to-empty, auto-create tags, deduplication, idempotence, exact-set result), 6 in `imager/test/ImagerTest.cpp` (`SetImageTagsTest`: round-trip, replace, clear, FileNotFound, untagged-after-clear, tag-query), 2 in `imager/test/MultiTargetTest.cpp` (`SetTagsMultiTargetTest`: parity after set, parity after replace). Created `docs/testing/tag-replace.md` (7/7 criteria, 100%). Updated `docs/testing/README.md` dashboard. All files clang-formatted. Full ctest run: 20/20 green.
- **Next Step**: Server handler/integration tests (M-E through M-I) remain pending the Crow server milestone. The compensation/rollback path in `MultiDatabase::setTagsForFile` is a known untested gap (requires fault-injection seam).

## [2026-06-23 15:00] - Phase 2 / plan-0022 test coverage backfill
- **Agent**: test-spec-writer
- **Task**: Create missing `docs/testing/` coverage entries for all Phase 2 (0022.SERVER.md) components that landed without coverage docs: `[server]`/`[auth]` config parsing, auth library (PasswordHash, UserStore, TokenService), imageradmin CLI, and D1 untagged-query. Add targeted test hardening where coverage was thin.
- **Outcome**: (1) Created four coverage docs: `server-config.md` (10/10 criteria), `auth-library.md` (21/21 criteria across three test classes), `imageradmin-cli.md` (9/9 criteria, 29 shell assertions), `untagged-query.md` (5/5 criteria). (2) Updated `docs/testing/README.md` dashboard with four new rows. (3) Added two targeted tests: `PasswordHashTest::testEmptyPasswordVerifies` (empty password is a valid PBKDF2 input — no prior test) and `TokenServiceTest::testJtiUniquenessAcrossIssues` (spec §5.3 mandates per-token random jti — not previously asserted). Both clang-formatted. (4) Full ctest run: 20/20 green.
- **Next Step**: Server handler/integration tests (M-E through M-I) and the end-to-end shell test (`server/test/test_api.sh.in`) are not yet implemented — they depend on the Crow server milestone (M-E). Coverage docs for those components should be created when that milestone lands.

## [2026-04-12 11:00] - Verbose/Normal output modes tests (spec 0016)
- **Agent**: test-spec-writer
- **Task**: Write comprehensive tests for the verbose and normal output modes redesign (spec 0016). Task #4 from the imagestore-output-redesign team.
- **Outcome**: (1) Fixed stale `--graph` tests (tests 3-6) in `imagestore/test/test_cli.sh.in` — they were passing for the wrong reason (`--graph` as unknown flag exits 1, and `printUsage()` contained "mutually exclusive"). Replaced with correct `-v -q` mutual exclusion tests. (2) Added 20 new shell tests covering: flag recognition, normal/quiet/verbose modes, no `[progress]` lines in normal mode, quiet mode produces zero output, verbose non-TTY notice, OK/DUP/ERR/SKIP result line formats with real images, `--dry-run` summary format, exit code 2 on errors. (3) Added `imagestore/test/OutputTest.cpp` — 21 CPPUnit unit tests for `SlotTracker` (14), `ResultLog` (5), and `PipelineStage` names (2). Wired into `imagestore/CMakeLists.txt` using `find_library(CPPUNIT_LIB cppunit)` pattern from other test modules. All 14 ctest suites pass (0 failures). Created `docs/testing/verbose-output.md` and updated `docs/testing/README.md` and `docs/testing/imagestore-cli.md`.
- **Next Step**: Verbose TTY ANSI rendering cannot be tested without a real PTY. Comma-separated thousands in statistics format not yet enforced by a test. Stage visibility in `--dry-run` + `-v` not automatically verifiable without TTY.

## [2026-04-11 14:30] - imagestore CLI shell tests
- **Agent**: test-spec-writer
- **Task**: Write CLI tests for the `imagestore` binary covering argument validation, mutual exclusion, help text, and config-not-found. Use shell scripts invoked via CMake `add_test`.
- **Outcome**: Created `imagestore/test/test_cli.sh.in` with 12 shell tests and updated `imagestore/CMakeLists.txt` to configure, chmod, and register the script as `imagestore_cli_tests`. All 11 ctest suites pass (10 existing + new). Created `docs/testing/imagestore-cli.md` and updated `docs/testing/README.md`. Key fix: wrapped each test in a subshell to avoid `set -e` aborting the script on the first failure.
- **Next Step**: Error-file skip behaviour and dry-run mode tests remain untested; both require a real config with valid storage roots — out of scope for headless CI.

## [2026-04-11 10:00] - Metrics library CPPUnit tests (MetricsTest.cpp)
- **Agent**: test-spec-writer
- **Task**: Write CPPUnit tests for all five metrics primitives (Counter, Gauge, Histogram, Timer, Snapshot/format) plus Metrics registry snapshot and reset. Task #10 (2.6 / B4, B9).
- **Outcome**: Created `/home/vibe/src/imager/metrics/test/MetricsTest.cpp` with 7 fixture classes and 44 tests. Created `metrics/test/CMakeLists.txt`. Wired `add_subdirectory(test)` into `metrics/CMakeLists.txt`. All 10 ctest targets pass (0 failures). Created `docs/testing/metrics-primitives.md` and updated `docs/testing/README.md`.
- **Next Step**: Concurrency stress tests for individual atomic primitives are not yet covered; low priority given the lock-free design is verified by the existing atomic semantics.

## [2026-04-08 00:00] - Phase B integration tests (MultiTargetTest.cpp)
- **Agent**: test-spec-writer
- **Task**: Write Phase B integration tests (B6, B7, B8, B10) for the imager project in a new file `MultiTargetTest.cpp`; register in CMakeLists.
- **Outcome**: Created `/home/vibe/src/imager/imager/test/MultiTargetTest.cpp` with 3 test classes and 5 tests. Updated CMakeLists.txt to include the new file. All 42 tests pass (0 warnings). Created `docs/testing/phase-b-multi-target.md` and `docs/testing/README.md`.
- **Next Step**: Additional Phase B criteria (B1–B5, B9) not yet covered; consult `docs/plan/0015.GAPS.md` for remaining gaps.

## [2026-04-14 16:30] - Memory regression test + Valgrind validation (Tasks #5, #7, #8)

- **Agent**: test-spec-writer
- **Task**: Phase 3 Valgrind validation, add Valgrind memory regression test to CTest, run full 15-suite test suite.
- **Outcome**: (1) Confirmed WhenAll SubTask fix eliminated all definite/indirect leaks — all 5 original Valgrind scenarios (baseline, new-file, duplicate, mixed, dry-run) report 0 bytes definitely/indirectly lost, 0 errors. (2) Created `imager/valgrind.supp` suppressing 35,496 bytes of third-party still-reachable memory (libglib, libgobject, libgomp, libheif, libav*) via broad `obj:*` patterns. (3) Created `imagestore/test/test_memcheck.sh.in` and added `imagestore_memcheck` CTest entry (guarded by `find_program(VALGRIND)`, 120s timeout). Test exercises two Valgrind scenarios: new-file import (Leaks A+B+C path) and duplicate import (Leak A path). Any definite/indirect leak fails with exit 1. (4) Full 15-suite CTest run: 15/15 passed, 0 failures, 13s total.
- **Next Step**: None — all tasks complete, zero regressions confirmed.

## [2026-04-08 10:00] - CPPUnit tests for config parser

- **Agent**: test-spec-writer
- **Task**: Write CPPUnit unit tests for `config/Config.cpp` covering 10 specified test cases: valid single/two-target parsing, missing file, empty file, malformed TOML, missing `root`, missing `database`, empty targets array, duplicate root paths, duplicate database paths.
- **Outcome**: Created `/home/vibe/src/imager/config/test/ConfigTest.cpp` (3 test fixtures, 10 tests total) and `/home/vibe/src/imager/config/test/CMakeLists.txt`. Updated `config/CMakeLists.txt` with `add_subdirectory(test)`. All 10 tests pass (`OK (10 tests)`, 0.01s).
- **Next Step**: Update `docs/testing/` status files for the config feature if tracking is desired.

## [2026-10-31 12:00] - G3 content download + DELETE shell test
- **Agent**: test-spec-writer
- **Task**: Write tests for checkpoint G3 (M-G): `GET /items/{id}/content` (Content-Type, Range/206/416, ETag/304) and `DELETE /items/{id}`.
- **Outcome**: Added `server/test/test_content.sh.in` (52 assertions), registered `server_content_test` (ports 19510–14) in `server/test/CMakeLists.txt`, wrote `docs/testing/items-content.md` and README row. Not yet run — build owned by g3-dev.
- **Next Step**: On "build is yours": regenerate, build, run `server_content_test` and the full suite; report server bugs to g3-dev.
- **Update 2026-10-31**: Ran after handover: server_content_test 52 passed / 0 failed; full ctest result recorded in final report.

## [2026-10-31 13:00] - G2 GET /items listing shell test
- **Agent**: test-spec-writer
- **Task**: Write tests for checkpoint G2 (M-G): `GET /items` by-tags (AND), `untagged=true`, all, pagination bounds, 401.
- **Outcome**: Added `server/test/test_list.sh.in`, registered `server_list_test` (ports 19520–24), wrote `docs/testing/items-list.md` and README row. Not yet run — build owned by g2-dev; contract (envelope/cap/untagged+tags) awaiting confirmation.
- **Next Step**: On "build is yours": regenerate, build, run `server_list_test` and the full suite; align assertions to the confirmed contract.
- **Update 2026-10-31**: After handover, contract confirmed; added 400/edge cases. server_list_test 79 passed / 0 failed; full ctest 27/27.

## [2026-10-31 14:00] - H1 per-item tag routes shell test
- **Agent**: test-spec-writer
- **Task**: Write tests for checkpoint H1 (M-H): `GET/PUT/POST /items/{id}/tags`, `DELETE /items/{id}/tags/{tag}`.
- **Outcome**: Added `server/test/test_item_tags.sh.in`, registered `server_item_tags_test` (ports 19530–34), wrote `docs/testing/item-tags.md` and README row. Not yet run — build owned by h1-dev; idempotency/validation decisions awaiting confirmation.
- **Next Step**: On "build is yours": regenerate, build, run `server_item_tags_test` and the full suite; align assertions to the confirmed contract.
- **Update 2026-10-31**: After handover: server_item_tags_test 111 passed / 5 failed (116 assertions). All failures stem from DELETE not percent-decoding the {tag} segment; reported to h1-dev. Full ctest 27/28.
- **Update 2026-10-31 (final)**: Added invalid-escape and literal-`+` DELETE checks. After h1-dev wired percent-decoding: server_item_tags_test 122 passed / 0 failed; full ctest 28/28.

## [2026-10-31 14:00] - H2 global tag routes e2e test
- **Agent**: test-spec-writer
- **Task**: Write end-to-end tests for H2 (`GET/POST /tags`, `DELETE /tags/{name}`)
- **Outcome**: Wrote `server/test/test_tags.sh.in`, registered `server_tags_test` (ports 19540–19544), added `docs/testing/tags-global.md` and dashboard row. Written against team-lead defaults; not yet run (build not handed over).
- **Next Step**: Wait for "build is yours", build, run, fix mismatches, record assertion count.
- **Update 2026-10-31 (final)**: Fixed duplicated upload fixture; server_tags_test 104 passed / 0 failed; full ctest 29/29.

## [2026-10-31 15:00] - I1 admin /users routes e2e test
- **Agent**: test-spec-writer
- **Task**: Write end-to-end tests for I1 (`GET/POST /users`, `GET/PATCH/DELETE /users/{login}`, last-admin guard).
- **Outcome**: Wrote `server/test/test_users.sh.in`, registered `server_users_test` (ports 19550–19554), added `docs/testing/users-admin.md` and dashboard row. Contract knobs (guard status etc.) are defaults from the plan; not yet run (build not handed over).
- **Next Step**: Wait for i1-dev contract and "build is yours"; build, run, align, record assertion count.
- **Update 2026-10-31 (final)**: After handover: server_users_test 118 passed / 0 failed; full ctest 30/30.

## [2026-10-31 16:00] - J1 hardening e2e test
- **Agent**: test-spec-writer
- **Task**: Write end-to-end tests for J1 (security headers, /stats, tag-name validation, body cap, error-code vocabulary, secret file, per-IP throttle).
- **Outcome**: Wrote `server/test/test_hardening.sh.in`, registered `server_hardening_test` (ports 19560–19564), added `docs/testing/hardening.md` and dashboard row. After handover: 249 passed / 0 failed; full ctest 31/31.
- **Next Step**: Root verifies and commits.

## [2026-10-31 17:00] - J2 TLS smoke test
- **Agent**: test-spec-writer
- **Task**: Write TLS smoke test for J2 (native TLS in imagerd).
- **Outcome**: Wrote `server/test/test_tls.sh.in`, registered `server_tls_test` (ports 19570–19574, SKIP_RETURN_CODE 77), added `docs/testing/tls.md` and dashboard row. Not yet built or run (build not handed over).
- **Next Step**: Wait for j2-dev contract and "build is yours"; build, run, align, record assertion count.
- **Update 2026-10-31 (final)**: Aligned to j2-dev contract (exit 2, "imagerd: TLS error:"); server_tls_test 29 passed / 0 failed; full ctest result below in report.

## [2026-10-31 18:00] - J3 full API end-to-end journey
- **Agent**: test-spec-writer
- **Task**: Write the single-journey end-to-end API test (plan §14.3, J3).
- **Outcome**: `server/test/test_api.sh.in` → `server_api_test` (ports 19580–19584); 69 assertions passed / 0 failed; full ctest 33/33. Docs: `docs/testing/api-e2e.md`, README row. No server bugs found.
- **Next Step**: Root reviews and commits.

## [2026-10-31 19:00] - Post-0022 fix-up checkpoint tests
- **Agent**: test-spec-writer
- **Task**: Tests for the 7 fix-up gaps (imageradmin last-admin guard + add validation; imagerd startup errors; SIGTERM drain; /auth/password throttle).
- **Outcome**: Extended `imageradmin/test/test_cli.sh.in` (75 passed / 0 failed); new `server/test/test_fixups.sh.in` → `server_fixups_test` (ports 19590–19593; 88 passed / 0 failed). Full ctest 35/35. Docs: `docs/testing/fixups.md`, `imageradmin-cli.md`, README row. Finding: mid-body uploads are not drained by SIGTERM (documented Crow behaviour); a stale imagerd from an earlier failed run held port 19591 and had to be killed.
- **Next Step**: Root reviews and commits.

## [2026-10-31 18:00] - Loose-ends tests (L1–L4)
- **Agent**: le-test (test-spec-writer)
- **Task**: Test bounded uploads/early 413/spool, trusted proxies + XFF, access log, configurable timings.
- **Outcome**: Added `server_loose_ends_test` (115 checks, ports 19600–19608) and `server_clientip_tests` (18 CPPUnit cases). Full suite 37/37 green, twice.
- **Next Step**: Superseded by the 19:00 entry (memory test now uses a padded MOV above the 256 MB threshold).

## [2026-10-31 19:00] - Loose-ends tests: TLS, MOV memory, AccessLog unit tests
- **Agent**: le-test (test-spec-writer)
- **Task**: Follow-up decisions from team-lead.
- **Outcome**: loose_ends test now 122 checks (290 MB MOV memory test (201, VmHWM ≈ 50 MB), TLS 413 case); `server_clientip_tests` has 26 cases incl. AccessLog::format. ctest -N = 37; green twice.
- **Next Step**: None.

## [2026-10-31 12:00] - Verify plan-0012 tidy-up (C1-L8)
- **Agent**: td-test
- **Task**: Independent build/test verification of the 0012 tidy-up: clang preset build + ctest x2, g++ build, -Werror negative test, IMAGER_WERROR=OFF, audit greps.
- **Outcome**: clang build clean, ctest 37/37 twice. g++ build-gcc builds clean (-Werror). Deliberate unused variable in metrics/Snapshot.cpp failed under clang (-Werror,-Wunused-variable); with -DIMAGER_WERROR=OFF (g++, scratch dir) it only warned and built. Probe reverted (grep confirms). 88/88 compile_commands entries carry -Werror. Minor residuals: redundant `static` inside anon namespace at ImagerTest.cpp:33; test files still use quoted "config/Config.h"; MovStreamValidatorImpl.cpp still has kIoBufferSize/kMaxPacketsToTry (plan only listed mov_validator.cpp).
- **Next Step**: Report to team-lead; ctest not run on the g++ build.

## [2026-10-31 13:00] - Re-verify after central-warnings CMake cleanup
- **Agent**: td-test
- **Task**: Re-run both-compiler builds, full ctest x2 and -Werror negative test after td-dev removed the per-target warning flags.
- **Outcome**: clang build clean, ctest 37/37 twice; g++ build-gcc clean. All 88 clang compile_commands entries carry `-Wall -Wextra -Wpedantic -Werror` (Crow via -isystem). Probe unused variable in metrics/Snapshot.cpp failed under both clang and g++; reverted (grep empty) and both rebuilt clean.
- **Next Step**: None.

## [2026-10-31 14:00] - Verify 0012 residual cleanup (kFoo, quoted includes, static)
- **Agent**: td-test
- **Task**: Rebuild both compilers, ctest clang x2 and g++ x1, re-run `\bk[A-Z]` and quoted-include greps.
- **Outcome**: clang and g++ builds clean (-Werror); ctest 37/37 on clang twice and on build-gcc once. `\bk[A-Z]\w*` grep over first-party .cpp/.h: 0 hits. Quoted `"config|coro|database|imager|blob|metrics|auth|server|validations/` includes: 0 hits.
- **Next Step**: None.

## [2026-10-31 16:00] - Streaming step tests (8 MB threshold)
- **Agent**: st-test
- **Task**: Equivalence, memory (library/server/imagestore dry-run) and AAE tests for the bounded-memory ingest change.
- **Outcome**: Added StreamingEquivalenceTest (18 cases), ImagerMemoryTests, server_streaming_mem_test, imagestore_dryrun_streaming_tests; LargeFileTest constants moved to 8 MB. After relaxing 3 expectations (lenient libheif, empty id on DuplicateFile, stage differences) all 40/40 pass on clang twice and g++ once. See docs/testing/streaming.md.
- **Next Step**: None.

## [2026-10-31 17:30] - Stream-validator equivalence (per-format) + large PNG
- **Agent**: st-test
- **Task**: Direct IStreamValidator vs IValidator tests for jpg/png/heic/nef/mov/aae, >8 MB noise PNG through addFile.
- **Outcome**: Added StreamValidatorEquivalenceTest (6 cases). Found two product bugs, reported and fixed by st-dev: HEIC stream validator rejected valid files; NEF stream validator (libraw_open_file) accepted a corrupt IFD0 offset the Blob validator rejects. Full suite 40/40 on clang x2 and g++.
- **Next Step**: None.

## [2026-10-31 18:00] - Interlaced PNG + final verification
- **Agent**: st-test
- **Task**: Add Adam7 PNG tests; re-verify after NEF clamped-stream fix.
- **Outcome**: Interlaced PNG (small, 1x1, >8 MB) accepted by Blob + stream validators and addFile; truncated interlaced rejected and agreeing (no product bug). NEF byte-4 case agrees. ImagerTests 108 cases. Full suite 40/40 clang x2, g++ x1.
- **Next Step**: Stand down.

## [2026-10-31 19:00] - Server metrics end-to-end test
- **Agent**: m4-test
- **Task**: Write `server_metrics_test` (ports 19640–19659) for `/stats` admin sections and `/metrics` Prometheus exposition.
- **Outcome**: 87 checks: auth/shape, exact counter deltas, cardinality, no sensitive data, Prometheus format validator, concurrency. 4 initial failures were test-side only (fixed). No product bugs. Suite 41/41 on clang x2 and g++ x1. See docs/testing/metrics.md.
- **Next Step**: None.

## [2026-10-31 22:35] - Structured access log tests
- **Agent**: l5-test
- **Task**: `server_access_log_json_test` (ports 19660–19666) and `AccessLogJsonTest` CPPUnit cases for JSON access log + X-Request-Id.
- **Outcome**: Tests written; first run found 2 product issues (JSON `bytes` 0 not null; empty client_ip on unmatched-route 404), reported to l5-dev. See docs/testing/access-log-json.md.
- **Next Step**: Re-run after fixes; full suite clang x2, g++ x1.

## [2026-10-31 23:10] - Structured access log tests: final
- **Agent**: l5-test
- **Task**: Finish access-log JSON tests and run full suite.
- **Outcome**: 135 shell checks + 15 CPPUnit cases. Found/fixed (by l5-dev) empty client_ip on unmatched routes; bytes decided always numeric. Suite 42/42 clang x2, g++ x1.
- **Next Step**: None.

## [2026-11-02 12:00] - fx2 tests: HEIC truncation, duplicate id, memory-report shutdown
- **Agent**: fx2-test
- **Task**: Write tests for F1/F2/F3 and verify the full suite.
- **Outcome**: Added HeicTruncationTest, DuplicateIdTest, server_heic_test and 3 imagestore_cli checks; tightened the equivalence test. 44/44 on clang x2 and g++ x1. See docs/testing/fixes-fx2.md.
- **Next Step**: None.

## [2026-11-04 12:00] - Graceful shutdown drain tests
- **Agent**: sd-test
- **Task**: Write `server_drain_test` for the new SIGTERM drain behaviour; update tests asserting the old cut-off.
- **Outcome**: `server/test/test_drain.sh.in` (85 checks, ports 19700–19707) registered in CMake; fixups drain-ul assertions flipped to 201/persisted; loose_ends l1 comment/check clarified. Suite 45/45 green twice on clang, once on g++. `docs/testing/drain.md` written.
- **Next Step**: Optionally add drain 503 access-log/metrics checks and a TLS late-request case.

## [2026-11-08 12:00] - AAE sidecar collision tests
- **Agent**: ae-test
- **Task**: Write tests for the AAE sidecar collision fix (keep-all semantics, `<parentId>_<aaeId>.aae`, legacy compat).
- **Outcome**: `AaeSidecarIntegrityTest.cpp` (16 cases, naming-independent integrity helper) and `server_aae_sidecars_test` (32 checks, port 19720). Failed on old code (12 imager_tests, 7 server checks), pass with the fix. 46/46 on clang x2 and g++ x1. See docs/testing/aae-sidecars.md.
- **Next Step**: None.

## [2026-12-03 20:00] - Transcode negotiation core tests (plan 0023 step 1)
- **Agent**: test-writer (t1-test)
- **Task**: Write the `transcode_tests` CPPUnit suite for the negotiation core (decision table, Accept parsing, param/extension parsing) from plan 0023, not from the implementation.
- **Outcome**: 116 cases in 9 files under `transcode/test/` plus a `Support` adapter; updated for the team-lead's six rulings (400-first ordering, strict params, Vary exactly when Accept consulted, dropped malformed elements, first-duplicate-wins, HEIC≡HEIF). Builds warning-clean with clang `-Werror`; `ctest -R transcode_tests` passes (124 incl. 8 dev sanity cases). See docs/testing/transcode-negotiation.md.
- **Next Step**: Step 2 tests (pixel primitives); server-level negotiation checks in step 7.

## [2026-12-03 22:00] - Transcode pixel primitive tests (plan 0023 step 2)
- **Agent**: test-writer (t2-test)
- **Task**: Write the step 2 unit tests (`targetSize`, `Resampler`, `Orientation`, `Exif`) into `transcode_tests` from the spec and the team-lead's decisions, not from the implementation.
- **Outcome**: 99 cases in 9 fixtures plus `PixelSupport` adapter and `PixelFixtures`/`TiffFixtures` helpers under `transcode/test/`. Rulings applied (identity for out-of-range orientation, ≥1 poll per row, 64 KiB truncation, longEdge 0 error, same-size byte copy). Warning-clean build with clang; `ctest -R transcode_tests` green (230+ cases) after relaxing two over-strict ramp-row assertions. See docs/testing/transcode-pixels.md.
- **Next Step**: Step 3 codec tests (JPEG/PNG decode/encode, EXIF from real files).

## [2026-12-03 23:30] - Transcode JPEG/PNG codec tests (plan 0023 step 3)
- **Agent**: test-writer (t3-test)
- **Task**: Write the step 3 codec tests (JPEG/PNG probe, estimate, decode, encode) into `transcode_tests` from the spec, 0027 TC-U03 and the team-lead's nine decisions, with fixtures and output checks built from raw libjpeg/libpng.
- **Outcome**: 115 cases in 11 fixtures plus `CodecSupport` adapter and `RawJpeg`/`RawPng`/`RawPngSpec`/`CodecFixtures` helpers. First run against the implementation: 6 of 350 failing, all test-side (libpng rejects ICC profiles shorter than 176 bytes or with an empty tag table; estimate monotonicity compared different aspect ratios); fixed, then green (352 cases). Mutation check recorded in docs/testing/transcode-codecs.md. See that file.
- **Next Step**: Step 4 tests (HEIC/NEF decoders); step 5 pipeline and measurement tests.


## [2026-12-03 22:40] - Transcode HEIC/NEF decoder tests (plan 0023 step 4)
- **Agent**: test-writer (t4-test)
- **Task**: Write the step 4 tests (HEIC/NEF probe, selection seams, decode paths, colour, limits, corrupt/truncated input, cancellation, estimates) into `transcode_tests` from the spec, 0027 TC-U04 and the team lead's seven binding decisions. HEIC fixtures are generated with libheif+x265; NEF references come from LibRaw directly; the committed iPhone HEIC and D40 NEF are run through the branches they reach, with paths forced for the rest.
- **Outcome**: 197 cases in 13 fixtures plus `HeicNefSupport`/`HeicNefDecode`/`HeicFixtures`/`NefFixtures`/`HeicTestUtil` helpers. First run 536/542; three library defects found and fixed by t4-dev (libheif ignores `max_total_memory`, NEF HalfSize ignored the pixel cap, tiny NEF gave OpenFailed); test-side fixes (damage targeted the thumbnail data). Lead rulings applied (strict HEIC, floor half-size, nclx inheritance). Lead's later rulings (empty/short -> Corrupt, dir/missing -> OpenFailed, source pixel cap on every NEF path) added and satisfied; flaky LibRaw missing-file result found and fixed. Final: `transcode_tests` 549 cases green, clang warning-clean. Mutation check: 13 of 14 mutants caught; strict-decoding flag unobservable (libde265 gives no warnings). See docs/testing/transcode-heic-nef.md.
- **Next Step**: Step 5 pipeline tests (probe -> cap -> estimate -> decode -> resize -> orient -> encode), reusing HeicFixtures/NefFixtures; TC-R01 measurements.

## [2026-12-03 23:55] - Transcode rendition pipeline tests (plan 0023 step 5)
- **Agent**: test-writer (t5-test)
- **Task**: Write the step 5 tests (`planRendition`/`runRendition`: every source x preset x output format, orientation, limits and estimate properties, metadata/ICC, HEIC/NEF fallback, cancellation, error and leak loops) from the spec, 0027 TC-U05 and the team lead's six decisions, checking outputs independently with raw libjpeg/libpng.
- **Outcome**: 109 cases in 12 fixtures plus `PipelineSupport` adapter and `PipelineFixtures`/`PipelineChecks`/`PipelineMatrix`/`PipelineHeicDamage` helpers (test-only `iloc` parser damages a real HEIC thumbnail item; real NEF previews damaged for the NEF fallback). First run 7 failures, all test-side (libjpeg rejects 65535 px dimensions; DCT-scaled JPEG short side off by one). Mutation check: 18 mutants in three rounds, 16 caught, 2 equivalent (OpenFailed retry on a vanished file; initial cancel poll). Tests added after the check: poll-count guard, TooLarge-thumbnail fallback case, `PipelinePlanTest`. Final: `transcode_tests` 658 cases green in about 77 s (about 50 s for the new cases), clang warning-clean. See docs/testing/transcode-pipeline.md.
- **Next Step**: Step 6 tests (cache, admission, service); TC-R01 measurements are the developer's.

## [2026-12-04 02:00] - Transcode cache, admission and service tests (plan 0023 step 6)
- **Agent**: test-writer (t6-test)
- **Task**: Write the step 6 tests (`DerivativeCache`, `Admission`, `NegativeCache`, `TranscodeService` with single-flight, eager queue, shutdown, metrics, real generations, and `[transcode]`/`media_url_ttl_s` config) from the spec, 0027 TC-U06–U09 and the team lead's seven binding decisions.
- **Outcome**: 185 cases in 16 fixtures in `transcode_tests` (helpers `SvcUtil`, `FakeJobs`, `SvcEnv`, `CacheCommon.h`, `AdmissionTestUtil.h`) and 32 cases in `config_tests`; about +4 s of the 81 s run. First run: 3 failures, two test-side (a held ticket hung the suite; the service helper used a `.jpg` path for PNG/HEIC/NEF sources) and one real cache accounting race under concurrent same-key overwrite; config run found booleans accepted for integer keys and integers for boolean keys. Both fixed by t6-dev. Team-lead ruling on the revision sweep (`^r[0-9]+$` directories only) added. Mutation check: 24 mutants in four rounds, all caught (mutants 1/7 isolated); FIFO test got a watchdog. Final: `transcode_tests` 849 and `config_tests` 57 cases green, clang warning-clean. See docs/testing/transcode-service.md.
- **Next Step**: Step 7 server wiring tests (`server_transcode_test`, TC-E01–09/13); TSan run of Admission/single-flight/shutdown remains open (0027 §8).

## [2026-12-04 02:40] - Live-server transcoding tests (plan 0023 step 7)
- **Agent**: test-writer (t7-test)
- **Task**: Write `server/test/image_probe.cpp` (independent libjpeg/libpng output checker), `image_make.cpp` (synthetic fixtures) and `server_transcode_test` (ports 20420–20429) for the step 7 server wiring: originals, negotiation, derivative content, ETag/304/HEAD/Range, 400/406/413/415/500/503, purge, restart sweep, startup errors, drain, eager thumbnails, `/capabilities`, `/stats`, `/metrics`; register it in the `regression` lane.
- **Outcome**: 689 checks in one script (five shell parts), about 41 s, 10 consecutive clean runs. First run 18 failures, all test-side (HEIC `irot=3` swaps dimensions, eXIf orientation on the PNG, HEAD `Content-Length: 0` is pre-existing, NEF thumb aspect tolerance, busy/drain timing: a blocked Crow worker stalls new connections, so probes share one connection and are retried). Drain updated to the team-lead ruling (running transcode completes with 200; queued request 503) and `ServiceShutdownTest` changed plus two cases added. Mutation check: 18 mutants, all caught; three needed new checks first (`If-None-Match: *`, original 304 counter, purge only after a successful delete). See docs/testing/transcode-server.md.
- **Next Step**: Step 8–10 tests (eager priority and drops, media URLs, warm-up); live fault journeys (TC-E07/E08) remain open.

## [2026-12-04 04:00] - Compatibility contract and load-sensitive tests (plan 0023 step 7 follow-up)
- **Agent**: test-writer (t7-test)
- **Task**: (1) adapt negotiation unit tests and `server_transcode_test` to the plain-GET compatibility contract (no `size`/`format` = original, Accept ignored); (2) find the `transcode_tests` case that fails under CPU load.
- **Outcome**: (1) `NegotiateRequestTest` and `SanityTest` updated, new `testExplicitFullOrAutoNegotiates`; `server_transcode_test` now 859 checks (plain GETs of all four image sources with six Accept variants, enabled and disabled; `?size=full`/`?format=auto` keep Vary and give the HEIC JPEG derivative); `transcode_tests`, `server_formats_test`, `server_pairing_matrix_test`, `server_media_corpus_test`, `server_decoder_gaps_test`, `server_transcode_test` green. (2) Under 4-6 concurrent copies: `CachePublishTest::testConcurrentReadersNeverSeePartialFile` (reads > 0), `ServiceNegativeTest::testPurgeRemovesCacheFilesAndNextGetRegenerates` (startup-scan double count) and `ServiceSanityTest::testSingleFlight` (shared temp dir) fixed; 18 loaded runs afterwards clean.
- **Next Step**: none open for step 7.

## [2026-12-04 06:00] - Cache scan/publish accounting tests
- **Agent**: test-writer (t7-test)
- **Task**: After t7-dev fixed the startup-scan double count in `DerivativeCache`, add deterministic tests (publish/purge while the scan is paused) and re-run `transcode_tests` under load.
- **Outcome**: `CacheScanRaceTest` (6 cases, seams `walked` and `beforeWalk`) compares `stats()` with the directory after publishes, overwrites and purges during a paused startup scan and eviction walk. Mutants: X1 survived the post-walk seam, so `beforeWalk` was added and then caught it; X2 caught by 4 cases; X3 survived until a case overwrote the oldest eviction candidate. Also fixed a `totalBytes` helper that threw on files removed concurrently. 858 cases; 18 of 18 runs with six concurrent copies green.
- **Next Step**: none open.

## [2026-12-04 08:00] - Signed media URL tests (plan 0023 step 9)
- **Agent**: test-writer (t9-test)
- **Task**: Unit tests for `auth::MediaUrlSigner` and a live-server test for signed media URLs (minting, use without Authorization, rejections, scope, precedence, revocation, expiry buckets, ttl 0, `/capabilities`, log leakage including the documented nginx `log_format`, metrics); register `server_media_url_test` on ports 20440–20459 in the `regression` lane.
- **Outcome**: `auth_media_url_tests` 50 cases in five fixtures (Python-computed HMAC vectors, every signed field tampered, every sig character flipped, bucket/short-TTL/future-bound math with an injected clock, `UserStore::credentialTag`) and `server_media_url_test` 236 checks in about 17 s (six daemons plus nginx, one auth database). First live run: 4 test-side failures (HEAD `Content-Length: 0`, absent 304 body file, over-long file names), then green; 3 repeat runs clean. Mutation check, 21 mutants plus variants, all killed by at least one level (M4, M6a, M8 only by unit tests; M9–M21 only live; a constant credential tag survived the signer tests, so `MediaUrlCredentialTagTest` was added). Files split to ≤ 230 lines (shell: main plus four sourced parts). Empty `Authorization:` header confirmed as "present" (401, no fallback). See docs/testing/transcode-media-urls.md.
- **Next Step**: Step 10 tests (warm-up API); browser smoke (TC-E14) remains manual.

## [2026-12-04 10:00] - Library warm-up tests (plan 0023 step 10)
- **Agent**: test-writer (t10-test)
- **Task**: Service unit tests for `TranscodeService::enqueueWarm` (blocking backpressure, never dropping, cancel/shutdown wake a blocked submitter, presets, per-origin outcome counts, priority, upload eager-queue drops unaffected) and a live test `server_warm_test` (ports 20460–20479, `regression` lane) for `POST/GET/DELETE /derivatives/warm`.
- **Outcome**: 43 cases in `ServiceWarm{,Queue,Cancel,Priority,Real}Test` plus `ServiceWarmCommon.h`, and `server_warm_test` with 296 checks in about 34 s (main script plus `warm_{lib,library,slow,observe}.sh.in`; daemons A, OFF, NOSEC, S, P, D, X, F). First build compiled; test-side fixes only: a held fake job at the warm-queue limit waited for the 30 s job timeout (counted as one failed job) and a PNG preview was asserted as JPEG. Added a listing-failure scenario that renames the `file` table through a second SQLite connection (no daemon seam; `fault_io` cannot reach `pread`). Three repeat live runs clean; registered in `tools/e2e-required-tests.json`. Mutation check with t10-dev: 30 mutants in rounds A–F, 27 killed, 3 equivalent (W6, W12, S6 wake variant); S5 and S15 survived the first time and got direct unit cases. A restore-with-old-mtime left stale mutated objects in later builds (found and fixed in the harness). See docs/testing/transcode-warm.md.
- **Next Step**: step 11 (E2E, soak, closing docs).

## [2026-12-04 12:00] - Transcode resource soak and Content-Type check (plan 0023 step 11)
- **Agent**: test-writer (t11-test)
- **Task**: `server_transcode_soak_test` (extended lane, port 20480): sustained mixed rendition load against `imagerd` at default `[transcode]` limits with `/proc` sampling, asserting a peak-RSS bound, FD/thread return to baseline, an RSS plateau across two phases, valid answers (no 500), and a clean drain; an assertion that error and JSON responses carry exactly one `Content-Type`; lane entries.
- **Outcome**: `soak_make` (photo-like JPEG/PNG/Adam7/HEIC generator) and four Python modules plus `test_transcode_soak.sh.in`; two phases of 72 distinct sources (24 MP JPEG, Adam7, grid HEIC, real NEF, damaged-preview NEF forcing LibRaw half-size/full) with uploads, 304/hit/abort traffic, a warm-up, a 12-client burst, eviction (cache cap 150 MB) and a drain with cold jobs in flight. 50 assertions, ~231 s, three consecutive green runs: VmHWM 437–462 MiB against a derived bound of 1477 MiB, reserved memory 346–424 MiB, settled RSS 327 MiB in both phases, FDs back to 48, threads 36 (baseline 24 plus 12 OpenMP pool threads), peak 130–141 threads (grid HEIC), no 500. The new `ct_once` checks in `server_transcode_test` (873 checks) found `POST /auth/login` and `GET /auth/me` sending two `Content-Type` headers (team lead fixed `AuthRoutes.cpp`). Test-side fixes during development: expected-type naming, NEF damage located by a JPEG marker walk (the first heuristic damaged the raw data), daemon drain lines added to the log allowlist. `server_transcode_soak_test` added to `extended` and `all`; `server_media_url_test` and `server_warm_test` added to `all`; `server_e2e_runner_test` and `server_fixture_manifest_test` pass. Observations: Crow logs `Broken pipe` errors for aborted clients; the PNG validator warns `IDAT: Too much image data` on Adam7 uploads. See docs/testing/transcode-soak.md.
- **Next Step**: one-hour repeat (TC-R03) and a real 45 MP NEF remain open.

## [2026-12-04 14:00] - Interlaced (Adam7) PNG validator tests
- **Agent**: test-writer (png-test)
- **Task**: Tests for the fix by png-dev that makes both PNG validators (blob `validate_png.cpp`, stream `PngStreamValidatorImpl.cpp`) read every Adam7 pass: valid images of all colour types / depths / odd sizes with no libpng warning, CRC-clean damage in late passes rejected, blob == stream, non-interlaced unchanged, manual `imagestore -n` check.
- **Outcome**: Shared in-memory generator `validations/png/test/{Adam7Fixtures,Adam7Cases,StderrCapture}` (libpng writer, hand-built PNG with raw-stream damage, IDAT rewrite with recomputed CRC, fd-2 capture). `ValidatePngAdam7Test` (4 tests, in `test_validate_png`) and `PngAdam7Test` (4 tests, own binary `png_adam7_tests`, ctest `PngAdam7Tests`, 0.3 s): 174 valid, 416 damaged, plus non-interlaced controls. Green on the fix, first build and run (libpng 1.6.56 does treat filter byte > 4 as an error). Mutation check with png-dev: (a) no interlace handling and (b) interlace handling with `height` rows only are caught by both suites (135-155/174 valid cases fail on the warning, 113-296/416 damage cases fail, only pass 6/7 and end cases in (a)); (c) blob-only fix is caught by `PngAdam7Tests`, (d) stream-only fix by both. `imagestore -n` on p12a/p3at/p3: 3 valid, no libpng warning. `ImagerTests`, jpeg/heic/nef/mov/aae validator suites green. See docs/testing/png-adam7.md.
- **Next Step**: none open; trailing-extra-data and gray/RGB tRNS Adam7 cases are listed as gaps.
