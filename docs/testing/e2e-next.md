# Plan0026 E2E implementation and remaining limits

Implementation record for [plan0026](../plan/0026.E2E_RECOVERY_AND_GAPS.md), building on the [plan0025 results](e2e-followup.md). This work adds executable coverage, fixes reproduced integrity/worker failures and keeps unsupported recovery behavior explicit.

**Status:** Local executable additions validated, including the genuine hour campaign. Design-dependent recovery behavior and unprovisioned camera/CI/macOS/device environments remain explicit below.

## Registered checks and execution

The ordinary configuration registers **79 CTest entries**, including **56 E2E entries**: ten additional registrations over the audited 69/46 baseline. The existing runner, sidecar-fault and capacity tests also gain cases. Scenario families and test registrations are different counts.

| New registration | Scenario families / purpose | Ports |
|---|---|---|
| `server_auth_lifecycle_gaps_test` | GAP-07/08/09/10; username recreation, enable/promote races, failed auth backend and throttle cardinality |20200–20219|
| `server_source_gaps_test` | GAP-11/12/13/14; source version races, exact reads, physical path aliases and source ownership |20220–20239|
| `server_saturation_gaps_test` | GAP-15/16; slow/blocked clients, actual storage prefix barrier and DB-blocked ingest |20240–20259|
| `server_proxy_inflight_test` | GAP-17/18; real nginx interruption, buffering, TLS, reload, trust and backend drain |20260–20279|
| `server_backup_read_gaps_test` | GAP-19; observed backup/delete boundary and exact stopped-writer restore to fresh roots |20280–20299|
| `server_concurrent_model_test` | GAP-23; 36 overlapping operation waves and four interrupted-transfer restart cases |20300–20319|
| `server_scale_model_test` | GAP-24; actual 100,000 HTTP-ingested items, modeled mutations, restart and full byte/table reconciliation |20320–20339|
| `server_crash_windows_test` | GAP-05/06/20; 20 deterministic storage/compensation/deletion/relocation shutdown cases and exact content reads |20340–20359|
| `server_decoder_gaps_test` | GAP-21/22; procedural codec/color variants and bounded malformed decoder inputs |20360–20379|
| `server_crow_patch_delivery_test` | GAP-26; clean cached Crow revision, all six patches, five incremental prefixes and exact idempotence |None|

The optional `server_model_soak_test` is registered only with `-DPHTO_ENABLE_SOAK_TESTS=ON`. It uses ports20400–20419, starts with 10,000 real HTTP ingests, then performs **at least 3,600 seconds of actual mixed modeled work**. It pins its owned daemon/admin executables for consistent restarts and streams complete histories to a JSONL artifact instead of growing the driver's in-memory history indefinitely. It is deliberately absent from the ordinary configuration.

Run the ordinary selections from the project root:

```bash
cmake --preset default
cmake --build --preset default -j 4
python3 tools/run-e2e.py --lane regression
python3 tools/run-e2e.py --lane extended
python3 tools/run-e2e.py --lane fault
python3 tools/run-e2e.py --lane media
python3 tools/run-e2e.py --lane proxy
python3 tools/run-e2e.py --lane all
```

For a dedicated hour-soak build, configure `PHTO_ENABLE_SOAK_TESTS=ON`, build its binaries, then use `python3 tools/run-e2e.py --build-dir <dedicated-build> --lane soak`. The strict runner rejects an ordinary build's absent soak registration. Ordinary runner lanes, including `all`, exclude the soak label even in an enabled build; a real-CTest regression verifies this. Direct full CTest in an enabled build includes the long test, so use a separate build when keeping those runs short matters.

The runner now locks a per-user file before discovery so competing builds/clones fail promptly without touching the owner's report/processes. Keep the lock inode after release; deleting a live flock path would permit independent locks. `PHTO_E2E_LOCK_FILE` permits intentional isolation in separate network namespaces and black-box runner tests. Direct CTest invocations still require port coordination across builds. All final compiler runs are serialized.

## Reproduced product failures and fixes

1. **Short small-file reads:** an input truncated after initial stat, or a read ending early without `badbit`, could leave unread allocation bytes in a frozen Blob and still succeed. Small-file import, validation-only and hash/read paths now require the exact expected byte count and EOF. The post-stat/short-read cases fail against the prior binary.
2. **Different versions seen by validator and hasher:** a streamed validator could approve valid A while a paused hash pass and later copy consumed same-size malformed B. The facade now compares device/inode, size, modification time and change time across filesystem-visible source versions, and streamed hash passes check their byte counts. Existing copy-time digest checks still verify every target's actual bytes. This is not an adversarial filesystem snapshot: a writer able to defeat all metadata observations remains outside the guarantee.
3. **Source aliases its storage destination:** copying could truncate caller-owned input; a peer failure could then remove that source during rollback. Both small and streamed paths now reject source/destination inode aliases before any target write. Regression cases preserve the original source through a deliberately obstructed peer.
4. **Aliased configured targets:** different spellings/symlinks, or hard links to one SQLite DB, bypassed string-only duplicate checks. Config validation now compares canonical root/DB paths and existing DB inode equivalence before opening the library. Distinct nested roots retain their existing accepted configuration behavior; they do not imply independent devices.
5. **Auth-store failure abandoned a network worker:** an auth lookup exception escaped admission/middleware and left a request hanging with `Worker Crash` in the log. Lookup step failures now differ from a missing user; middleware and upload header admission catch the store exception and return a generic500 while preserving hardened headers and healthy recovery.
6. **Rejected child deletion removed its bytes:** the cascade continued after a failed child DB deletion and could unlink bytes still owned by a committed row. It now returns an error before that child's storage cleanup. Per-replica delete compensation also restores tags, original-name keys, own companion ownership and surviving children's parent bindings. The strengthened sidecar regression failed before these changes and passes after them.
7. **Reset connection crashed Crow's worker handler:** repeated throwing `remote_endpoint()` calls failed with ENOTCONN after client reset. The new [Crow patch](../../third_party/crow/crow-endpoint-error.patch) obtains the actual peer once with an error-code overload, rejects an already-disconnected socket and reuses the accepted address. It introduces no guessed trusted address. Saturation cancellation cases require the absence of `Worker Crash` afterward.

The sixth Crow patch overlaps earlier hunks. The [patch applicator](../../third_party/crow/apply_patch.cmake) therefore recognizes an already-applied ordered prefix by reversing it on disposable copies of affected files. It never reverses the live source to probe it. The delivery test verifies pristine application, every older prefix upgrading to identical final bytes, repeat application and fail-closed handling of incompatible edits. All source comes from the already-cached pinned Git revision; the check downloads nothing.

Test-only phase/read helpers are preload libraries scoped to exact owned paths and explicit arm/event/release files. They are not linked into the application. Phase events must actually fire; missing releases terminate the helper after a bounded deadline so an unexercised fault cannot quietly pass.

The metadata snapshot is a single-fault compensation improvement, not a distributed transaction. A second failure during restoration can still leave partial state; the existing `getCompanion()` step-error behavior is not repaired here. The new original-name lookup also has no dedicated `file_id` index, so its delete-time work can scan the name table at large catalog sizes. The100k journey exercises a bounded number of such deletions, not a deletion-throughput benchmark.

## Scenario traceability

**Contract checks** assert shipped behavior. **Characterization** records an uncertain/unsupported outcome with mandatory unaffected-content and recovery checks. A passing characterization is not approval of the observed behavior.

| Family | Executed coverage and remaining scope |
|---|---|
| GAP-01 cascade ownership | New failing-before/fixed-after gate preserves a rejected child's exact bytes and complete metadata. Full atomic parent-plus-children rollback, prior successful child deletions and unlink repair remain design work. |
| GAP-02 relocation recovery | Existing one-root/metadata-update failure findings remain; this work adds crash/read observations, not automatic relocation repair. A repair gate is deferred with its implementation. |
| GAP-03 metadata compensation | Per-replica delete compensation now restores original names, tags and companion/parent state; the rejected-child E2E checks all relevant rows. Nonfatal parent indexing and compensation double faults still require policy/recovery design. |
| GAP-04 damaged-copy reads | Existing corruption/unreadable-primary experiments remain explicit findings. This work does not add checksum-aware read repair or promise that matching ETags verify stored bytes. |
| GAP-05 storage/compensation crashes | Small/streamed actual-prefix interruption; closed-storage/pre-DB interruption; three-target compensation with each failed target position. Recorded DB/file inventories, retry and stopped-writer restoration preserve anchors. No crash-triggered automatic reconciliation was observed. |
| GAP-06 deletion/relocation shutdown | Actual deletion, each root's rename and companion-update windows under SIGKILL, forced SIGTERM and early-release SIGTERM. Forced spool cleanup, phase events and unaffected acknowledged bytes checked. Multiple-child/legacy-name windows and full recovery atomicity remain outside this matrix. |
| GAP-07 username reuse | API/CLI delete/recreate, role changes, new/keepalive requests and held receiving uploads. **Finding:** an unexpired old token can revive and inherit the recreated account's current role. Permanent account-instance revocation needs a design; disable/re-enable/password-change behavior remains as documented. |
| GAP-08 enable/promote races | 18 API/API, API/CLI and CLI/API schedules against disable/delete/demote, with complete legal-order/surviving-admin/session checks. This is a bounded set of schedules, not exhaustive concurrency proof. |
| GAP-09 auth DB unavailable | Failed lookups before middleware/header admission, no unauthorized media/account mutation, generic errors, no worker abandonment, busy-timeout failure and exact recovery. |
| GAP-10 throttle cardinality | 4,352 distinct login/IP entries within one live30s window, expiry/prune-trigger recovery, trusted/untrusted XFF behavior and correct/incorrect credential races. Memory/latency samples are observations; the pruning threshold is not a hard active-entry cap. |
| GAP-11 independent source reads | Deterministic valid-validation/malformed-hash in-place split for import/dry-run, plus mutation between a completed and paused target copy. Final accepted bytes are independently verified. No hostile metadata-restoration snapshot guarantee. |
| GAP-12 stat/read and cap races | Import/dry-run post-stat shrink, growth across threshold/limit and replacement; exact early-EOF handling. Changed-source rejection is allowed; arbitrary mutable-file success is not required. |
| GAP-13 path/source ownership | Lexical/symlink/hardlink target aliases; nested-root configuration observation; in-root source import and CLI deletion ownership; small/streamed self-copy with failed peer. |
| GAP-14 read/mount faults | Source EIO/early-EOF/EINTR plus12 injected stored-primary full/Range read cases. Four real private read-only mount cases cover target/spool and128KiB/9MiB uploads, actual EROFS proof, exact baseline/anchor/cleanup and same-content RW retry. Target remount happens during observed request receipt before any target output opens; spool remount is before request. Actual open-writer RO transitions, real-device read faults and hardware disconnect remain untested. |
| GAP-15 network saturation | Two/four/eight slow headers, bodies and unread readers; unfinished TLS handshakes and mixed HTTP/TLS clients. Probe latency/RSS/FDs and recovery recorded. Queue occupancy uses actual spool/write evidence; open-connection counts alone do not prove blocked workers. No calibrated idle/admission SLA is claimed. |
| GAP-16 blocked pipeline | Held DB lock plus full-body client cancellation, and actual4MiB target-write barrier with queued uploads; bytes/DB/spools/recovery checked. A lost client response can hide a commit. Decoder-heavy queued-pipeline combinations and more worker configurations remain. |
| GAP-17 proxy cancellation | Actual nginx buffering on/off, HTTP/TLS canceled receipt and full/Range response, unlinked-but-open proxy temp-file evidence, lost acknowledgement and deduplicated retry. Interrupted clients are not required to roll back an already committed item. |
| GAP-18 reload/TLS/trust | Test-owned nginx HUP during upload/download, verified TLS termination, real two-hop trusted/untrusted chains, graceful backend accepted upload and forced timeout producing edge failure. Existing cap tests remain reused. |
| GAP-19 backup/delete | Observed DB-before-files cutoff followed by parent/child deletion and tag/upload changes proves a naive live copy has missing referenced files despite a valid SQLite DB. This is a reported limitation. Supported stopped-writer backup restores all five tables/exact bytes into fresh roots, survives restart and accepts healthy writes. No online snapshot protocol was added. |
| GAP-20 relocation reads | Full/Range/conditional requests during rename and partial companion update, including failure, check exact successful bodies and framing on the **same TCP socket**. Transient/failed reads remain characterized rather than forced to200. |
| GAP-21 decoder corpus | 15 accepted variants: JPEG420/422/444; PNG gray/RGBA/palette/16bit and genuine >8MiB noise; rotated/multitrack video; progressive JPEG, Adam7 PNG, HEIF and existing real HEIC/NEF. Client upload concurrency1/4/8 against a daemon configured with8HTTP threads and three targets. Additional licensed camera families remain unavailable, rather than represented by renamed duplicates. |
| GAP-22 decoder bounds | 14 malformed small/streamed variants under live-verified1GiB address-space and10/12s CPU limits. All rejected with400BrokenFile and subsequent healthy three-target ingest; measured peaks recorded. This demonstrates those inputs, not a general decoded-pixel/security bound. A timeout/kill would be a finding, never a graceful-rejection pass. |
| GAP-23 concurrent model | Fixed-seed36 waves/144 operations with overlapping invocation intervals, real-time-constrained legal serial mutation outcomes, exact metadata/bytes and four canceled/lost-response restart cases. One case observes both replica commits before losing the response. Tag-write follow-up reads are explicitly outside an atomic write/read guarantee. |
| GAP-24 scale/soak | Real100k HTTP ingest and full model reconciliation passed on both compilers. The separate10k/small-JPEG hour campaign passed3600.01s of active work,1,108,616 modeled operations and2,782 interrupted transfers, ending with exactly10k items. Mixed-size/decoder-heavy media, sidecars and backups are separate journeys, rather than combined into this hour workload. No SQL-seeded catalog or sleep-based soak. |
| GAP-25 runner ownership | SIGINT/SIGTERM during controlled discovery/setup/startup/report phases, real CTest fixture timeout, stale-report removal before discovery, TERM-ignoring descendants and competing-lock ownership. These checks certify the owned process group, not a service detached into a separate session. SIGKILL cannot run cleanup; no external supervisor guarantee is claimed. |
| GAP-26 delivery | Clean cached dependency patch application/upgrades/idempotence; pinned downloadable CI artifact steps and a separate sanitizer job. Remote CI dispatch and macOS execution remain unverified: this environment has no connected workflow runner/CLI or macOS host. |
| GAP-27 devices/power loss | No new physical-device or VM power-loss claim. Private tmpfs faults and process interruption do not establish independent disk failure or power-loss durability. A disposable VM/block-device harness and an agreed durability contract remain prerequisites. |

## Reports, dependencies and final validation

Structured reports under each build's `Testing/` include `auth-lifecycle-gaps.json`, `concurrent-model-{model,scale,soak}.json`, `concurrent-model-soak-history.jsonl`, `crash-windows-observations.json`, `decoder-gaps.json` and `saturation-gaps.json`. These preserve full proof where CTest's captured JUnit output truncates verbose stdout. Reports contain owned test data and redact credentials in failure diagnostics.

No packages were installed. Tests reuse the existing compilers/system libraries, Python standard library, ffmpeg, nginx and private user/mount namespace capability. If a future environment lacks a package, installation remains an explicit user action with the reason stated. Scripts neither install dependencies nor alter global nginx/host mounts.

The manual Linux workflow now uploads reports on success/failure and includes a provisioned Clang ASan/UBSan job; it installs no packages. Workflow syntax checking is not remote execution. The sanitizer selection excludes preload fault helpers and fixed-RSS guards; existing dedicated Valgrind coverage remains the leak-regression gate.

Ordinary integration results after the final production fixes:

- Clang21.1.8 Release: **79/79 passed**, zero skipped/failed/error cases;341.65 seconds with four CTest jobs.
- GCC15.2.0 Release: **79/79 passed**, zero skipped/failed/error cases;310.36 seconds with four CTest jobs.
- Clang ASan/UBSan: **9/9 passed**, zero skips;60.53 seconds. Includes library, DB, MOV, config, auth admission, framing, concurrency and format/TLS checks. Leak detection is disabled for retained external codec allocations; the dedicated Valgrind test passed in both full suites.
- Final strict smoke runner: **4/4 passed**, zero skips;2.18 seconds, with exact selected/reported-case reconciliation.
- Both full JUnit reports were independently checked for exactly79 distinct cases and no failure/error/skip elements. Compiler runs were serialized; the independent pinned hour workload continued during them, so these durations are not dedicated-host performance benchmarks.
- Eight ordinary lane manifests matched registration exactly. A separate offline configuration with the hour option enabled matched all nine selections, including the explicit soak lane; no dependencies were downloaded.
- C++/C formatting, shell/embedded Python syntax, workflow YAML and99 local Markdown links were checked. Clean Crow checks verify six patches, five upgrade prefixes, exact reapplication and incompatible-source rejection.

The genuine hour campaign also completed successfully:

- CTest **1/1 passed**, exit0;3618.15 seconds including setup/final verification. The measured active mixed-work campaign lasted **3600.0107 seconds**.
- **277,154 overlapping four-operation waves /1,108,616 modeled operations**,2,782 interrupted transfers and6,548,777 assertions. All final metadata/byte checks passed; the initial and final modeled catalogs contained exactly10,000 items.
- Interruptions comprise2,771 incomplete-body cancellations and11 controlled restart cases: seven partial-body lost-response cases and four externally observed committed/full-body operations whose acknowledgements were lost. All four observed commits survived restart exactly. The final owned hour workspace was removed after clean daemon exit.
- The1,792 resource samples cover12 server-process epochs. Sampled descriptors stayed39 and threads18; sampled RSS ranged43,412–45,444KiB, with peak sampled HWM45,568KiB. These samples and periodic clean restarts do not prove an indefinitely running process cannot leak.
- `model-soak.xml` was independently checked for one executed case with no failure/error/skip. The report's pinned daemon SHA256, `0be624f87668ab3a6dd6dd14dbc7776e132b6211e2f015c8f314c544a72eb77d`, matches the final Clang executable. The run used an isolated CTest development registration of the same configured soak template; the optional repository CMake registration/manifest was verified separately offline.
- Full operation histories and resource/checkpoint records remain in `Testing/concurrent-model-soak-history.jsonl` and `concurrent-model-soak.json`. They record actual schedules and outcomes, rather than deriving success from elapsed time alone.
- An independent parse checked all277,154 contiguous history records for four operations, actual client overlap and a legal mutation ordering. The detailed history is342,737,179 bytes and is retained under the ignored build directory, not committed as a fixture.
