# End-to-end suite

Implementation of [plan 0024](../plan/0024.E2E_TESTING.md), incorporating its [review](../plan/0024.E2E_TESTING.review.md). Updated 2026-11-15. The existing 46-test baseline was built and passed on Linux before implementation (87.40 seconds, CTest with four jobs). The first expansion registered 55 tests; [follow-up coverage](e2e-followup.md) brings the current build to 69. Historical percentages in feature documents describe their original acceptance criteria, not complete system coverage.

The [follow-up plan](../plan/0025.E2E_REMAINING.md) defines 28 further scenarios. Their [implementation record](e2e-followup.md) distinguishes passing checks, measured findings and remaining combinations.

## Running

From the project root, build normally, then use the strict runner:

```bash
cmake --preset default
cmake --build --preset default -j 4
python3 tools/run-e2e.py --lane smoke
python3 tools/run-e2e.py --lane regression
python3 tools/run-e2e.py --lane extended
python3 tools/run-e2e.py --lane fault
ctest --preset default --output-on-failure -j 4
```

The strict runner rejects missing tools/binaries, empty selections, and skipped required tests. It writes JUnit results to `build/Testing/e2e-<lane>.xml`. Use `--build-dir build-gcc` for another configured build. Direct CTest runs retain explicit skip reporting for local optional prerequisites. All existing server shell missing-tool guards now return 77, with matching CTest properties, rather than reporting a successful test.

These are **local test selections**. No hosted CI or nightly schedule is configured by this change. Linux socket access is necessary: the execution sandbox here disallows sockets, so live-server verification runs outside that sandbox. Resource tests require Linux `/proc`; GNU/Linux tools remain prerequisites of several older scripts. macOS has not been certified.

## New executable coverage

| CTest name | Main checks | Port block |
|---|---|---|
| `server_fixture_manifest_test` | Hash and byte-length identity of all six committed format fixtures; runs as a fixture prerequisite of new journeys | None |
| `server_storage_faults_test` | Small/streamed storage failure at each of three targets; metadata insert failure/compensation at each target; complete tag replacement/global deletion rollback; SQLite busy timeout; retry and restart | 19740–19759 |
| `server_interop_test` | Mixed CLI import, source timestamps, retries/error-file semantics, dry-run/delete, API retrieval, live admin CLI changes, CLI/API last-admin race, directory-isolated sidecars | 19760–19779 |
| `server_persistence_test` | Media/tags/users/tokens across restart; fallback with one missing copy; all copies missing; config restart boundary; replica reorder/loss/SQLite backup restore; adding/restoring a third replica | 19780–19799 |
| `server_concurrency_test` | Barrier-released 2/8/32 duplicate uploads; distinct uploads/reads; atomic whole-tag replacement; delete/read/reupload races; duplicate and distinct same-parent sidecars; parent-arrival races; competing admins; eight daemon workers | 19800–19819 |
| `server_formats_test` | Six real format fixtures; extension aliases; corrupt/truncated input; filename selection/validation; JPEG 8 MiB boundaries; oversized AAE; exact JSON cap; header-only Expect rejection; exact ranges/ETags; verified TLS upload/download, request IDs and drain rejection | 19820–19839 |
| `server_lifecycle_e2e_test` | Signature/issuer rejection; token expiry, secret rotation, same-secret restart, throttle reset; receive-stage SIGKILL; spool creation failure/recovery; double-fault compensation characterization | 19840–19859 |
| `server_resource_soak_test` | Forty sequential real HEIC decodes, default arena policy and explicit operator override; independent files/DB integrity; measured peak RSS below 400 MiB | 19860–19879 |
| `server_resource_extended_test` | 1,000 repeated invalid/duplicate/read/health operations; bounded FD/thread/RSS; 10,000 unique valid JPEGs uploaded through HTTP and paginated exactly once | 19880–19899 |

Five new CPPUnit cases in `ImagerTests` exercise compensation and conditional tag cleanup through independent SQLite connections, including faults on every target. These supplement the live daemon checks; they do not replace them.

Each new journey is standalone, using Bash plus Python's standard library and the existing codec libraries through the application. Helpers follow the copied-helper convention. No new application libraries or test framework were added. TLS uses locally generated certificates and trust verification, never `-k`.

New oracles compare ordered logical contents of all five media tables, independently enumerate exact stored paths and bytes (including sidecar `storage_id`), and run SQLite integrity/foreign-key checks. Replica parity alone is insufficient; acknowledged IDs and expected fixture bytes are checked independently. SQLite backups use its backup API, not unsafe copies of live database files.

Temporary inputs, configs, auth stores, spool directories, and replicas are isolated per test. PID ownership and deadlines bound process startup/shutdown. Independent scripts own disjoint port blocks. Simultaneous invocations against the **same build** must be serialized externally; probing a port is not reserving it. Failure diagnostics are printed or saved under ignored `e2e-artifacts/` with credentials redacted.

## Scenario traceability

“Automated” identifies executable assertions for the main workflow. “Partial” means the original row asked for additional combinations that are explicitly listed here; it must not be read as exhaustive certification. Existing feature tests are reused instead of copying their assertions into another script.

| Plan ID | Owner(s) | Disposition |
|---|---|---|
| AUTH-01 | `server_api_test`, `server_interop_test` | Automated bootstrap and sessions |
| AUTH-02 | `server_auth_test`, `server_authz_test`, `server_formats_test` | Automated auth/admin boundaries and conditional-content authentication; not an exhaustive Cartesian product of every bad-token variant and method |
| AUTH-03 | `server_users_test`, `server_interop_test` | Automated live API/CLI disable, enable, promote, demote and deletion with existing token |
| AUTH-04 | `server_authz_test`, `server_users_test`, `server_interop_test` | Automated password changes/resets and existing-token behavior |
| AUTH-05 | `imageradmin_cli_tests`, `server_users_test`, `server_interop_test` | Automated last-admin guards, including CLI/API competition |
| AUTH-06 | `server_lifecycle_e2e_test`, `auth_token_tests` | Automated expiry, tampering, issuer, restart and secret rotation |
| AUTH-07 | `server_authz_test`, `server_hardening_test`, `server_loose_ends_test`, `server_fixups_test`, lifecycle | Automated thresholds, isolation, expiry/reset and restart |
| AUTH-08 | `server_concurrency_test`, interop | Automated competing demotions with surviving enabled admin; all delete/disable permutations are not enumerated |
| ING-01 | `server_api_test`, `server_formats_test` | Automated core ingest and exact retrieval |
| ING-02 | API, formats, concurrency, persistence | Automated duplicate identity across names/aliases, workers and restart |
| ING-03 | formats, `imagestore_dryrun_streaming_tests`, `ImagerTests` | Automated existing format fixtures and aliases; independent MP4/HEIF container corpus remains deferred |
| ING-04 | formats, interop | Automated empty/garbage/mismatch/unsupported/missing inputs and subsequent healthy operation |
| ING-05 | formats | Automated header precedence, basename stripping, Unicode/query, controls/encoded NUL and bounds |
| ING-06 | interop | Automated concurrent mixed CLI import then API retrieval |
| ING-07 | interop | Automated API import then stopped-server CLI duplicate/dry-run/content-hash delete |
| ING-08 | interop | Automated failed-path skip, repair, removal from error file and retry |
| ING-09 | interop, CLI/dry-run streaming tests | Automated logical no-write semantics and dry delete |
| ING-10 | interop, `imagestore_cli_tests`, `imagestore_output_tests` | Automated relative paths/internal spaces/Unicode/comments/output modes/argument validation |
| ING-11 | interop, `TimestampTests` | Automated small and streamed source timestamps at stored-file precision, before oracle reads update atime |
| ING-12 | formats, streaming tests | Exact 8 MiB JPEG and 64 KiB JSON boundaries, oversized AAE; per-format limits covered below E2E level; no invented boundary generator for every codec |
| TAG-01 | `server_tags_test`, `server_item_tags_test`, storage faults | Automated mutation, binding cascade and failed-operation rollback |
| TAG-02 | `server_list_test`, API | Automated AND/untagged truth table and bad filters |
| TAG-03 | list/tags/users tests, resource extended | Automated pagination validation and fixed 10k dataset traversal |
| TAG-04 | tags/item-tags/list tests | Automated UTF-8/control/encoding validation; not an exhaustive Unicode corpus |
| TAG-05 | items/item-tags/tags tests, persistence | Automated bad/absent IDs and cascade cleanup |
| GET-01 | API/formats/persistence/resource tests | Automated exact content and response metadata |
| GET-02 | formats | Automated exact ranges, malformed/multi ranges, suffixes, EOF and 8 MiB cap; empty-416 keepalive framing |
| GET-03 | formats, content test | Automated weak/list/wildcard/nonmatching ETag and authentication ordering |
| GET-04 | persistence | Automated HTTP fallback to second stored copy |
| GET-05 | persistence | Automated missing-all-copies content 404 and subsequent restore |
| GET-06 | existing drain/fixup tests, resource tests | Partial: slow/disconnected transfer handling and resource bounds; dedicated download-cancellation soak remains future work |
| AAE-01 | `server_aae_sidecars_test`, interop | Automated parent-first content identity and both replicas |
| AAE-02 | sidecars test, persistence | Automated orphan relocation and restart persistence |
| AAE-03 | interop, `ImagerTests` | Automated CLI directory isolation and existing library case-insensitive pairing; image/video preference matrix remains lower-level/future coverage |
| AAE-04 | interop | Automated API basename namespace separated from path-bearing CLI namespace |
| AAE-05 | sidecars test, persistence | Automated sidecar-only delete and parent cascade |
| AAE-06 | concurrency, sidecars test | Automated identical and distinct same-parent sidecars, exact bytes and parent-arrival races; collision fix predates this suite |
| CON-01 | concurrency | Automated 2/8/32 same-content bursts |
| CON-02 | concurrency | Automated distinct ingest with simultaneous reads/stats |
| CON-03 | concurrency | Automated disjoint competing whole-tag replacement |
| CON-04 | concurrency | Automated repeated delete/read and reupload ordering; exact successful bytes |
| CON-05 | concurrency | Automated mixed small/streamed ingest and sidecar arrival |
| FLT-01 | storage faults | Automated all-target small/streamed storage obstruction and retry, independent of root permission bypass |
| FLT-02 | storage faults, `DatabaseCompensationTest` | Automated every-target insert compensation and generic HTTP error |
| FLT-03 | storage faults, compensation tests | Automated complete tag-state replacement/global-deletion compensation |
| FLT-04 | storage faults | Automated real SQLite busy-timeout exhaustion and recovery; early lock-release success is not separately parameterized |
| FLT-05 | lifecycle | Automated spool-path obstruction and restore; disconnect cleanup also owned by drain/loose-ends tests |
| FLT-06 | — | Deferred: actual ENOSPC needs an isolated capacity-limited filesystem; never fill the host filesystem |
| FLT-07 | lifecycle | Automated double-fault experiment reports residual state, verifies unrelated content and manual restoration; relocation/delete double-fault variants remain future work |
| FLT-08 | storage faults | Automated three replicas and failures at every index |
| LIFE-01 | persistence, interop, storage faults | Automated committed state, users/tokens/tags and exact bytes across restart |
| LIFE-02 | existing config/fixups/TLS tests | Automated startup validation; every OS-specific failure mode is not enumerated |
| LIFE-03 | persistence, lifecycle | Automated port/secret disk changes wait for restart |
| LIFE-04 | `server_drain_test`, formats TLS | Automated accepted uploads/downloads complete; late requests get 503 and close |
| LIFE-05 | drain/loose-ends tests | Automated bounded forced drain exit 3 |
| LIFE-06 | lifecycle | Receive-stage SIGKILL characterized with committed-state integrity; arbitrary storage/DB kill windows remain future work |
| LIFE-07 | persistence | Automated healthy reorder; divergence/empty-primary behavior reported explicitly |
| LIFE-08 (review addition) | persistence | Automated replica-loss observation, adding empty replica and documented SQLite backup restore |
| OPS-01 | TLS test, formats | Automated protocol/trust and hostname rejection plus verified content journey |
| OPS-02 | hardening/loose-ends/formats | Automated exact caps, declared/chunked requests, Expect header-only rejection and auth precedence |
| OPS-03 | loose-ends/client-IP tests | Automated trust/CIDR/XFF behavior; real reverse proxy service deployment deferred |
| OPS-04 | hardening/loose-ends/formats/tags/users | Automated malformed inputs/escaping, including encoded NUL regression |
| OPS-05 | `server_metrics_test` | Existing exact counter/cardinality/privacy/concurrency checks reused |
| OPS-06 | metrics/access-log/loose-ends/storage faults | Existing complete log/privacy checks plus injected generic-500 path; request IDs on TLS/drain |
| OPS-07 | access-log/drain/formats tests | Automated 204/304/416 and late-503 framing/header behavior; routing errors retain Crow semantics |
| RES-01 | memory/streaming/concurrency/resource tests | Automated existing 64/200 MiB guards, mixed parallel streaming, server HEIC guard and operator override environment; no claim of every-concurrency RSS certification |
| RES-02 | resource extended | Automated 1,000 mixed operations with fixed tolerances; disconnected-upload long soak remains future work |
| RES-03 | resource regression, CLI HEIC RSS test | Real HEIC measurement automated; diverse progressive-JPEG/NEF/4K-HEVC decoder corpus deferred pending licensed samples |
| RES-04 | resource extended | 10,000 real HTTP-ingested items automated; multi-GiB transfer and 4–10 TB certification deferred |

## Defects found and fixed

- A SQLite trigger rejection was classified as a duplicate, so the API could report success for an uncommitted item. Trigger constraint failures now remain errors; true key/unique constraints retain their existing mapping.
- Failed multi-target tag replacement restored bindings but left newly created global tags on successful peers. Compensation now restores the full logical tag state. Conditional deletion of an unused new tag is a single prepared statement under the DB mutex, preserving another item's adopted tag.
- Default `addFile(path)` discarded source directories before sidecar pairing. It now carries the original path into the existing basename/source-directory split, retaining basename metadata and API filename behavior.
- Crow opened static files after sending success headers, so a concurrent deletion could produce a truncated successful download. A small local patch opens before success and retains ownership while streaming in the existing 16 KiB chunks; it does not buffer whole files. Local ownership survives Crow's per-chunk response resets.
- Encoded NUL in the filename query was silently truncated by Crow's C-string query access. Upload validation now rejects it before decoding into a filename.
- Crow inserted status text into a documented empty 416 response. An explicit zero-length response and a small Crow patch preserve empty-body/keepalive framing.

The two new Crow patches are applied with the existing idempotent patch mechanism. They are narrow changes against the pinned Crow version and must be reviewed again when that dependency is upgraded.

## Characterized limits and remaining external work

Missing first-target metadata can hide a populated secondary; adding an empty target does not repair it automatically. The persistence test prints that finding and verifies restoration from a good replica before serving normally. This suite does not add automatic repair.

SIGKILL during receive can leave an upload spool because destructors cannot execute. Tests report the observed count and verify acknowledged media remains intact. A second failure during DB compensation can leave replica divergence; the double-fault experiment records exact residual row counts and verifies manual restoration. Neither behavior is presented as transactional recovery.

The catalog above explicitly limits coverage where the original plan required a broader matrix or external environment. A real capacity-limited filesystem, diverse licensed decoder files, genuine additional MP4/HEIF containers, multi-GiB transfer provisioning, hosted scheduling and macOS portability remain outstanding. These are not represented by no-op passing tests or silently skipped assertions.

## Verification record

Baseline: Linux, Clang Release, 46/46 passed before changes; all six committed fixture identities verified. New runner skip behavior was checked with a deliberately missing `PATH`: representative old/new server scripts and the CLI streaming script return 77. Integrated Clang Release verification: **55/55 passed, zero skips**, 79.51 seconds with four CTest jobs, including the extended workload and Valgrind test. The final concurrency driver made 1,366 assertions and formats/transport made 287 assertions. Both new Crow patches were checked for idempotent reapplication. GCC 15.2.0 Release verification: **55/55 passed, zero skips**, 69.17 seconds with four CTest jobs. The default build uses Clang 21.1.8. `ImagerTests` contains 145 passing cases including the five new compensation/cleanup cases.

The strict-runner guard was also exercised with a synthetic CTest result: CTest exit zero plus a skipped required test correctly fails the runner, and an empty selection fails before execution. These checks are distinct from application scenario coverage.

Observed resource measurements on this host (KiB from `/proc`): sequential HEIC
peak 215,540; explicit arena override peak 160,532. The 1,000-operation soak retained
39–40 open descriptors and approximately 39 MiB RSS. These are measurements for this
fixture and host, not universal decoder limits. The receive-crash experiment left
one spool file; the deliberately failed compensation left row counts `[1, 0]`
before test-only manual restoration. Both are explicitly reported findings.

Strict smoke runner verification: **4/4 passed**, zero skips, 2.15 seconds.
All 27 server shell templates passed Bash syntax checks; the new embedded Python
compiled, touched C++ files passed clang-format checks, and `git diff --check` passed.
