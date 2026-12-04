# Testing: Transcode Cache, Admission and Service (plan 0023 step 6)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §7 (derivative cache), §8 (resources, threading, eager thumbnails, drain),
§10 (config, metrics), §12 step 6; `docs/plan/0027.TRANSCODING_TESTING.md` TC-U06, TC-U07, TC-U08, TC-U09
**Status**: complete (known gaps below)
**Coverage**: 4/4 TC criteria covered (TC-U06, U07, U08, U09); gaps listed below
**CTest suites**: `transcode_tests` (185 new cases, about +4 s of the 81 s run) and `config_tests` (32 new cases)

Written from the spec and the team lead's seven binding decisions (cache layout/accounting, admission, service, eager
queue, shutdown, metrics, config), not from the implementation. The developer's smoke tests (`ServiceSanityTest.cpp`,
`TranscodeConfigSanityTest` in `ConfigTest.cpp`) are separate and not counted here.

Determinism: the cache, negative cache and service take an injected wall clock (`NowFn`); the service takes fake
`PlanFn` / `RunFn` jobs (`FakeJobs`) that count, order, block on gates and fail on demand; the cache takes
`write`/`sync`/`rename` fault seams; `DerivativeCache::evict()` / `waitIdle()` replace sleeps. Barriers are polled
conditions (`waitUntil`, 2 ms steps); the longest fixed sleeps are 150 ms. Permission-based faults stand in for a full or
read-only disk (a tiny tmpfs needs root) and are skipped when running as root.

## Test Inventory

### TC-U06 — `DerivativeCache` (65 cases)

| Suite (file) | Cases | Covers |
|---|---|---|
| `CachePathTest` | 11 | id validation (64 lowercase hex; short, long, uppercase, non-hex, `/`, NUL, whitespace, `..`), preset names, revision `r1`, `<dir>/r1/<id[0:2]>/<id>.<preset>.<jpg\|png>`, six distinct paths, tree creation, InvalidArgument before any path, traversal id reaches nothing, per-key lookup |
| `CachePublishTest` | 14 | exact bytes, mode 0640 (umask 0 and 022), temp file in `tmp/` on the same device (rename seam), write→sync→rename order with exactly one sync and rename, destination invisible during write and sync, no temp left, short writes completed, overwrite accounting, shard dir on demand, concurrent readers never see a partial file (40 alternating 200/300 kB publishes, 3 readers), concurrent same-key publishers keep bytes/files exact, 8×10 distinct-key publishers |
| `CacheFaultTest` | 11 | write ENOSPC, partial write then error, sync EIO, rename EXDEV: false, temp removed, destination absent, `writeFailures` counted, accounting unchanged; failed overwrite keeps the old file; later publish succeeds; read-only shard / tmp / r1 directories and a mode-0 tmp (root: skipped); recovery after the fault |
| `CacheSweepTest` | 9 | startup empties `tmp/` (files and subdirs), deletes `r0`, `r2`, `r10` (prefix trap), keeps `r1` and a foreign `notes/`, startup scan initialises bytes/files, missing `tmp/` recreated, restart agrees with disk, accounting across publish and overwrite, `evict()` recomputes from disk, `stop()` idempotent and prompt |
| `CacheEvictTest` | 8 | startup eviction oldest-first down to ≤ 90 % (800..900 of 1000), exactly at the cap = nothing, under the cap = nothing, publish crossing the cap evicts and keeps the newest, synchronous `evict()` over files added behind its back, periodic walk (30 ms interval) without any publish, a refreshed hit survives eviction, evicted file is a miss |
| `CacheEntryTest` | 12 | symlink (existing and dangling), directory and FIFO entries are misses and are replaced by publish (never written through a link), 24 h touch rule with the injected clock (stale touched, 23 h50 untouched, threshold follows the clock, no second touch within a day), purge of all six paths only (neighbour in the same shard and another id kept), purge accounting, idempotence, removes links/dirs but never their targets |

### TC-U07 — `Admission` (37 cases) and service concurrency (13 + 12 + 8 cases)

| Suite (file) | Cases | Covers |
|---|---|---|
| `AdmissionBasicTest` | 15 | slots, memory budget, whole budget allowed, oversize = TooLarge at once (also saturated, also `tryAcquire`), zero-byte takes a slot, RAII ticket (destructor, idempotent release, move, move-assign), refused outcome holds no ticket, free resources granted with an expired deadline, 5000-cycle leak loop |
| `AdmissionQueueTest` | 14 | FIFO (4 waiters, 20 rounds of 3), strict FIFO (a small later request never passes an earlier big one), waiter granted when memory frees, `max_waiting` 0 and full queue = Busy at once, timeout = Busy after the deadline, timeouts leak nothing, expired deadline when blocked, timed-out head does not block the queue, waiting gauge, `tryAcquire` free / yields to a waiter / works after the waiter timed out |
| `AdmissionShutdownTest` | 8 | shutdown wakes every waiter with ShuttingDown (not at the 30 s deadline), later acquire/tryAcquire refused, held tickets stay valid, idempotent, gauges zero, 900-iteration failure-path leak loop, 8-thread stress with slot/budget invariants, stress with shutdown mid-flight |
| `ServiceFlightTest` | 13 | one leader for 8 threads on one key (plan and run called once, one file), followers get the leader's path and bytes, failure fan-out (6 threads) then remembered, follower times out while the leader continues (not cancelled, not remembered, later Hit), three keys run in parallel (gauges: running 3, reserved 3000), same id different preset/format = different keys, slots bound parallelism (Busy at once with no waiting room, retry succeeds), a waiter starts when a slot frees, hit never touches admission (slot held, hit served, miss Busy), negative replay answers before admission, no slot leak after failing / throwing / timed-out jobs |
| `ServiceEagerTest` | 12 | eager generates the thumb, PNG source → PNG else JPEG (HEIC, NEF → JPEG), non-image / invalid ids refused, disabled eager refuses, queue of 4 + 1 in flight: 5 queued, 5 dropped and counted, dropped never run, cached key skipped, negative-cached key skipped, eager result serves the next request as a Hit, eager yields to a waiting interactive request (memory-blocked scenario; start order interactive, interactive, eager), eager waits for a slot and the waiter goes first, eager failure remembered, queue stops accepting after `beginShutdown` and queued jobs are dropped |
| `ServiceShutdownTest` | 10 | everything in flight (running leader, follower, admission waiter, 2 eager jobs): `shutdown` true and prompt, all ShuttingDown, no extra job ran; shutdown results never negative-cached; running eager job cancelled; requests after shutdown refused; idle shutdown idempotent; `beginShutdown` then `shutdown`; gauges zero; destructor after shutdown |

### TC-U08 — negative cache (15 + 14 cases)

| Suite (file) | Cases | Covers |
|---|---|---|
| `NegativeCacheTest` | 15 | Failed / TooLarge with message remembered, 10 min TTL on the injected clock (9:59 alive, 10:01 gone and dropped), lookup does not extend the expiry, put renews it, replace status/message, key isolation (id, preset, format), bounded LRU (capacity 3 and the default 4096 with 5000 inserts), lookup refreshes recency, `eraseId` removes all six keys of the id only and is idempotent, concurrent use keeps the bound |
| `ServiceNegativeTest` | 14 | Failed reused (plan/run called once), six failure kinds remembered, plan-time TooLarge and admission TooLarge (estimate > budget) remembered, expiry on the injected clock (9:50 alive, 10:10 re-run), retry after expiry succeeds once the source is fine, key isolation through the service, OpenFailed not remembered and retried, Busy not remembered, job timeout = Failed and remembered (cancel observed once), 4100 failing keys: store bounded at 4096, newest remembered, oldest retried, purge clears negatives of that id only, purge removes cache files and the next get regenerates, hostile ids in `purge` touch nothing outside |

### Service with real generation and metrics (13 + 8 cases)

| Suite (file) | Cases | Covers |
|---|---|---|
| `ServiceRealTest` | 13 | genuine pipeline jobs: 1200×800 JPEG → 512-wide thumb (checked with libjpeg), 0640 file, then Hit with one job; no upscale; PNG RGBA stays PNG with alpha; JPEG → PNG output; thumb/preview/full are separate files; the committed HEIC and NEF through the service; 6 threads on one progressive-JPEG key → one job, one path, one file; 3 keys in parallel; corrupt source = Failed and remembered; missing source = Failed, not remembered, succeeds once the file exists; pixel cap and memory budget → TooLarge remembered / no job run; eager thumbs of JPEG and PNG sources |
| `ServiceMetricsTest` | 8 | scripted scenario: whole `requests[preset][result]` matrix compared cell by cell (miss, hit, busy, failed incl. replay, too_large) plus `jobsRun`; `note()` fills original / not_modified / unsupported; gauges while a job runs and a request waits; cache gauges and evictions (cap 250 B, 3 × 120 B); publish failure (read-only `r1/`): Generated with bytes, empty path, `writeFailures` 1, nothing remembered, next get regenerates; InvalidArgument for bad ids and non-Derivative renditions (no job, no files); restart serves from the existing cache; startup sweep through the service |

### TC-U09 — config (32 cases, `config_tests`)

| Suite (file) | Cases | Covers |
|---|---|---|
| `TranscodeConfigParseTest` | 13 | defaults (absent and empty section), every key parsed, spec ranges (`max_concurrent` 1..64, `max_waiting` 0..256), boundaries of all other ranges (lo, hi, lo-1, hi+1), negative / 2^32 / int64 max rejected, wrong types (string, float, bool for ints; string and int for bools; non-string `cache_dir`), errors name section, key and value, `media_url_ttl_s` default 86400 / 0 / boundaries 0..31536000 / types, disabled section needs no `cache_dir` (also with an impossible thread budget), `loadConfig` never touches the filesystem for `cache_dir`, other sections unaffected |
| `TranscodeConfigValidateTest` | 19 | valid dir; missing, empty, a file, unwritable (root: skipped); inside a root (also deeper), equal to a root, containing both roots, inside the second root; symlink alias into a root, symlinked root compared by real path, symlink to an outside dir accepted, `..` paths normalised, a name that only prefixes a root (`root1-cache`, `root10`) accepted; messages name `cache_dir` / the offending path / `threads`; thread budget strict (`max_concurrent + max_waiting` 6 needs threads ≥ 7), limits (1+0 vs 2 threads; 64+256 vs 320/321), `threads = 0` uses `hardwareThreads`, explicit threads ignore it |

## Progress Log

- **2026-12-04**: Suite written (185 transcode + 32 config cases) against the headers t6-dev published, with the
  binding decisions of the team lead. First run: `transcode_tests` 849 cases, 3 failures: two test-side (my
  `AsyncAcquire` kept a ticket forever and hung the suite; `SvcEnv::get` always used a `.jpg` source path) and one real
  defect, byte accounting drift under concurrent same-key overwrite (fixed by t6-dev with a commit mutex). `config_tests`:
  `loadConfig` accepted TOML booleans for integer keys and integers for boolean keys (fixed by t6-dev). Three further
  full runs stable. Added cost about 4 s of 81 s.
- **2026-12-04 (later)**: Team-lead ruling on the startup sweep (only directories matching `^r[0-9]+$` other than `r1`):
  `CacheSweepTest` now asserts that directories `r0`, `r2`, `r10`, `r99` are removed and a file `r7`, `readme`,
  `restore/`, `rx/`, `r/`, `r1x/`, `notes/` and a symlink `r3` (target untouched) survive. The FIFO case got a watchdog
  thread after a mutant made `publish` block on `open()` of the FIFO. Mutation check (24 mutants, four rounds): all caught,
  see below. Final: `transcode_tests` 849 + `config_tests` 57 cases green, clang warning-clean.

## Mutation check (2026-12-04)

t6-dev applied each round tagged `// MUTATION n`, I built and ran the suites, attributed failures by test name, and
t6-dev restored from backup (final `grep -rn MUTATION transcode config` empty).

| # | Mutant | Caught by |
|---|---|---|
| 1 | no `fdatasync`/`rename` (direct write) | `testWriteSyncRenameOrder`, `testDestinationInvisibleWhileWriting`, `testTempFileIsInTmpOnSameFilesystem`, fault cases, FIFO case |
| 2 | eviction to 100 % instead of 90 % | `testStartupEvictsOldestDownToNinetyPercent` + 3 evict cases |
| 3 | `stat` instead of `lstat` (symlink is a hit) | `testSymlinkIsAMissAndPublishReplacesIt` |
| 4 | every hit refreshes the mtime | `testRecentHitIsNotTouched`, `testTouchThresholdFollowsTheClock`, `testTouchedFileIsNotTouchedAgainWithinADay` |
| 5 | mode 0644 | `testPublishedFileModeIs0640`, `testModeIs0640UnderPermissiveAndTypicalUmask` |
| 6 | revision sweep by `r1` prefix keeps `r10` | `testStartupDeletesOtherRevisionTrees` |
| 7 | temp file left behind on failure | `CacheFaultTest` write/sync/rename/overwrite/read-only cases |
| 8 | LIFO waiter queue | `testWaitersAreServedInArrivalOrder`, `testOrderHoldsOverManyRounds`, `testSmallLaterRequestNeverPassesAnEarlierBigOne` |
| 9 | `tryAcquire` ignores waiters | `testTryAcquireYieldsToAWaiter`, `testEagerYieldsToAWaitingInteractiveRequest` |
| 10 | oversize request queues instead of TooLarge | 3 `AdmissionBasicTest` cases, `testAdmissionTooLargeIsRemembered` |
| 11 | timed-out waiter stays in the queue | `testTimedOutHeadDoesNotBlockTheQueue`, `testTimeoutReleasesNothingAndLeaksNothing` |
| 12 | `beginShutdown` does not wake waiters | `testShutdownWakesAllWaitersWithShuttingDown`, `testGaugesAreZeroAfterShutdownDrains`, stress-with-shutdown, `ServiceShutdownTest::testGaugesAreZeroAfterShutdown` |
| 13 | two leaders per key | `testSameKeyHasExactlyOneLeader`, `testFollowersGetTheLeadersPath`, `testFailureFansOutToEveryFollower`, `testManyThreadsOneRealJob` |
| 14 | Busy negative-cached | `testBusyIsNotRemembered` |
| 15 | TooLarge not negative-cached | `testPlanTooLargeIsRemembered`, `testAdmissionTooLargeIsRemembered`, `testPixelCapIsTooLargeAndRemembered`, scripted metrics |
| 16 | slot leak when `run` throws | `testNoSlotLeakAfterFailingJobs` |
| 17 | hit takes an admission slot | `testHitNeverTouchesAdmission` |
| 18 | negative TTL ignored | `testExpiredEntryIsGoneAndForgotten`, `testLookupDoesNotExtendTheExpiry`, `testRememberedForTenMinutesOnTheInjectedClock`, `testRetryAfterExpirySucceedsOnceTheSourceIsFine` |
| 19 | `purge` keeps negatives | `testPurgeClearsNegativesOfThatIdOnly`, `testPurgeRemovesCacheFilesAndNextGetRegenerates` |
| 20 | OpenFailed negative-cached | `testOpenFailedIsNotRemembered`, `testMissingSourceIsRetriedOnceTheFileExists` |
| 21 | follower timeout cancels the leader | `testFollowerTimesOutWhileLeaderContinues`, `testFollowerTimeoutIsNotRemembered` |
| 22 | root check one direction only | `testCacheDirContainingATargetRootIsRejected` |
| 23 | thread check `>` instead of `>=` | `testThreadBudgetIsStrict`, `testThreadBudgetAtTheLimits` |
| 24 | `hardwareThreads` ignored for threads = 0 | `testThreadsZeroMeansHardwareConcurrency`, `testExplicitThreadsIgnoreTheHardwareCount` |

Mutant 1 and 7 overlap (1 changes the temp path), so 7 was re-run alone. Lessons: a mutant that makes `publish` open a
FIFO blocks forever, hence the watchdog in the FIFO case; mutants 11 and 12 slow the suite to the waiters' deadlines.

**2026-12-04 (step 7 ruling):** `beginShutdown()` is now the soft stop (new generation and admission waiters get
ShuttingDown, eager queue dropped and running eager job cancelled, cache hits still served); a running interactive job
finishes and publishes; `shutdown(deadline)` adds the hard cancel. `testShutdownResultsAreNeverRemembered` now calls
`shutdown()` before waiting for the leader; new cases `testBeginShutdownLetsARunningInteractiveJobFinish` and
`testAfterBeginShutdownNewGenerationIsRefusedButHitsAreServed`.

**2026-12-04 (load sensitivity and the scan accounting fix).** Under six concurrent copies of the suite three cases failed:
`ServiceNegativeTest::testPurgeRemovesCacheFilesAndNextGetRegenerates` (cache gauges), `CachePublishTest::
testConcurrentReadersNeverSeePartialFile` (`reads > 0`: reader threads had not run before the 40 publishes ended) and
`ServiceSanityTest::testSingleFlight` (fixed shared temp directory, clashed between copies); later also
`CacheEvictTest::testPeriodicWalk...` (the `totalBytes` helper threw when eviction removed a listed file). The first was a
real defect: a file published while the startup scan was walking was counted twice (publish and scan `fetch_add`).
t7-dev replaced it with a journal (`reconcile` stores the walked total for untouched paths plus the current `lstat`
state of every path a publish or purge touched during the walk; the eviction unlink subtracts the size actually removed
under the same lock) and added two test seams, `DerivativeCache::Options::beforeWalk` (journal armed, nothing read yet)
and `walked` (after the walk, before reconcile). Tests: `CacheScanRaceTest` (6 cases: scan paused after and before the
walk, eviction walk paused after and before, over-cap eviction with a concurrent publish, purge and an overwritten
candidate; oracle = the directory). Mutants: X1 (old `fetch_add` double count) caught only by the `beforeWalk` case;
X2 (no touched-path reconcile) caught by 4 cases; X3 (eviction subtracts the walked size) caught by the overwritten
candidate. Other fixes: `SvcEnv::start()` waits for the startup work, the reader test publishes until 30 reads happened,
sanity directories carry the pid, `totalBytes` tolerates files removed meanwhile. `transcode_tests Suite::case` runs one
case. Final: 858 cases, 18 of 18 runs green with six concurrent copies.

## Known Gaps

- "No eviction until the startup scan has finished" is not directly observable without a seam that delays the scan;
  `evict()` waiting for the scan is exercised only implicitly.
- Valid-looking but truncated cache files are trusted on read by design (decision 1); no test pins that policy beyond
  "only a regular file is a hit".
- Power-loss behaviour of `fdatasync`/`rename` cannot be tested; the write → sync → rename order and the
  invisible-until-rename property are.
- `shutdown(deadline)` returning false for a job that never returns is not tested (a hung job would hang the suite).
- Thread-sanitizer runs of Admission/single-flight/shutdown (0027 §8 item 6) are not part of this step.
- Follower accounting on metrics (follower of a successful flight counts as Miss) is covered only through the
  per-`get()` scripted scenario, not with concurrent followers.
- A non-empty directory tree at a derivative path is replaced by publish according to the developer; only an empty
  directory is asserted.
- Mutation 16 leaks memory by design; the suite is not run under LSan with mutants.

## Notes

- Interpretations flagged for review: the startup sweep removes only directories matching `^r[0-9]+$` other than `r1` (team-lead ruling); a negative-cache replay counts
  as `failed` / `too_large` in the request matrix; plan-time failures do not increment `jobsRun`; the eager worker
  retries on Busy. All confirmed by t6-dev.
- The step-6 `ServiceRealTest` uses the committed HEIC/NEF fixtures through the macros already defined for
  `transcode_tests`.
