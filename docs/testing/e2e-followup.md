# Follow-up E2E implementation

Implementation record for [plan0025](../plan/0025.E2E_REMAINING.md), building on [plan0024 coverage](e2e.md). The current build registers **69 CTest entries**, including **14 additions** in this follow-up. This document distinguishes passing contract checks, characterization findings and remaining combinations.

[Plan0026](../plan/0026.E2E_RECOVERY_AND_GAPS.md) expands the next 27 scenario
families against this baseline; its [implementation record](e2e-next.md)
distinguishes executable additions, product fixes and remaining combinations.

## Run selections

```bash
cmake --preset default
cmake --build --preset default -j 4
python3 tools/run-e2e.py --lane regression
python3 tools/run-e2e.py --lane extended
python3 tools/run-e2e.py --lane fault
python3 tools/run-e2e.py --lane large
python3 tools/run-e2e.py --lane media
python3 tools/run-e2e.py --lane proxy
python3 tools/run-e2e.py --lane all
```

`all` selects ordinary E2E checks; a full `ctest --preset default` also runs library/unit checks. The optional [plan0026 hour soak](e2e-next.md) has its own explicit selection. The strict runner checks the independently tracked required test names in [e2e-required-tests.json](../../tools/e2e-required-tests.json), reconciles selected versus reported cases, rejects skipped/incomplete/failed reports, deletes stale reports and terminates its owned process group on interruption.

The ordinary tests need the same existing build dependencies and tools. Corpus generation uses the installed ffmpeg plus a small generator linked to the existing JPEG/PNG/HEIF libraries. The real-proxy selection uses nginx installed separately by the user. Neither the runner nor the CI workflow installs packages or changes system services.

The `fault` selection includes real capacity tests in a private user/mount namespace: bounded **2 MiB tmpfs / 64 inodes**, private propagation, explicit kernel-ENOSPC evidence and cleanup. Missing namespace capability is skip77 locally and a failure in the strict required selection. It does not fill/remount the host filesystem. The large-file selection requires **15 GiB free workspace disk**; its sparse inputs and real redundant copies live under the build directory, not the RAM-backed `/tmp`.

## New registered checks

| Test | Coverage | Reserved ports |
|---|---|---|
| `server_sidecar_faults_test` | DATA-05/06/07, AUTH2-04; metadata/cascade/relocation faults, complete oracles, restore/retry, tag races and early lock release |19900–19919|
| `server_pairing_matrix_test` | MEDIA-03; image/video preference, ambiguity, arrival orders, case and CLI/API source isolation |19920–19939|
| `server_auth_admission_test` | AUTH2-01/02/03; receiving-request revocation/expiry,21 route/method pairs, mixed last-admin mutations and reused connections |19940–19959|
| `server_transfer_failures_test` | NET-01/02/03; canceled HTTP/TLS downloads/uploads, slow clients and recovery |19960–19979|
| `server_transfer_extended_test` |1,000 total HTTP/TLS cancellations, resource bounds, retry identity and exact bytes |20160–20179|
| `server_raw_protocol_test` | NET-04/05; conflicting/invalid framing, appended-request isolation, HEAD/OPTIONS and Range/delete races |19980–19999|
| `server_data_recovery_test` | DATA-01/02/03/04/08/09/10; injected I/O/finalization errors, deterministic mutable source, partial-commit crash, alias/corruption/backup/read-error experiments |20000–20019|
| `server_media_limits_test` | MEDIA-01; six formats at independently configured byte cap−1/cap/cap+1, API and CLI real/dry-run, transport cap interaction |20020–20039|
| `server_media_corpus_test` | MEDIA-02/05; fresh genuine MP4/HEIF, progressive JPEG/Adam7 PNG,4K HEVC MOV, existing HEIC/NEF and workers1/4/8 |20040–20059|
| `server_large_files_test` | MEDIA-04; actual >2 GiB and >4 GiB upload, duplicate, streaming download/hash, near-EOF Range, CLI dry-run/delete |20060–20079|
| `server_model_journey_test` | RUN-02;10,000 initial items,1,000 fixed-seed mixed mutations/reads, four clean restarts, exact global/item tags and media model reconciliation |20080–20099|
| `server_capacity_faults_test` | DATA-01; actual target byte/inode exhaustion and spool capacity failure, unrelated bytes, cleanup and retry |20120–20139|
| `server_proxy_journey_test` | NET-06; actual isolated nginx, request/response buffering on/off, caps, trust, auth, Range/ETag, backend failure/restart |20140–20159|
| `server_e2e_runner_test` | RUN-01; black-box runner with malformed, missing, partial, duplicate, skipped, false-success and stale reports; interruption/child cleanup including TERM-ignoring descendants |None|

Tests own their processes/configs and never use the global nginx service. Separate regression/extended transfer ports avoid collisions under parallel CTest. Separate CTest invocations using the same reserved blocks must still be serialized across builds.

## Plan traceability

| Scenario | Implemented evidence and limits |
|---|---|
| DATA-01 | Real capacity/inode/spool ENOSPC verified in private bounded mounts, plus independently evidenced injected ENOSPC. |
| DATA-02 | Target and spool small/streamed write/close errors; event files prove the test hook fired. |
| DATA-03 | Replace/truncate/unlink after hashing and before copy using the public stage callback in a separate driver process. Other mutation timings remain unexplored. |
| DATA-04 | Duplicate under another source name currently does not register its pairing alias; reported as a finding. |
| DATA-05 | Cascade DB/unlink failure observations, unaffected-anchor checks and manual restoration/retry. Atomic deletion is not claimed. |
| DATA-06 | One-root relocation and companion-update failures, actual paths/ownership and duplicate-parent retry behavior. Full automatic recovery is not claimed. |
| DATA-07 | `file`, `original_name`, `file_companion` and parent-update fault stages, paired/orphan cases. Nonfatal parent indexing divergence is reported. |
| DATA-08 | Deterministic SIGKILL between externally observed A commit and B held behind a DB lock; restoration checked. Storage/compensation/relocation kill windows and power loss remain untested. |
| DATA-09 | Unreadable/truncated/bit-flipped first copy, healthy second copy, GET/Range/ETag/metadata observations. This reports absent corruption detection, not automatic repair. |
| DATA-10 | Internally consistent live SQLite backup during immutable uploads and exact stopped-writer restore; reversible read failures. Active-delete files+DB snapshot atomicity remains untested. |
| NET-01 | HTTP/TLS full and Range cancellations, resource settling and exact successful retry. |
| NET-02 | Declared/chunked upload cancellation around64 KiB/8 MiB boundaries,1,000 combined cancellations in extended mode, no partial commit/spool leak. |
| NET-03 | Health/useful work with eight stalled ingress clients and four unread responses against eight workers. Full worker saturation/admission-timeout policy remains unmeasured. |
| NET-04 | Invalid/conflicting/negative/overflow lengths, CL+TE, bad chunks, surplus/partial bodies, appended authorized request isolation, duplicate-CL/Expect behavior. |
| NET-05 | Reused-connection auth revocation, HEAD/OPTIONS and16 exact Range/delete schedules. Relocation races and a broader HTTP-method policy are not certified. |
| NET-06 | Real nginx journey and healthy backend restart with buffering on/off. In-flight proxy restart/cancellation combinations remain untested. |
| AUTH2-01 | Revocation/expiry while receiving a body and demotion before admin admission; password changes retain documented token behavior. |
| AUTH2-02 |21 protected route/method pairs with existing resources and invalid/regular/admin credentials. No assertion of every possible malformed token/payload combination. |
| AUTH2-03 | Mixed disable/delete/demote guards via API/API and API/CLI, disabled spare admin and surviving enabled-admin checks. Concurrent enable/promote permutations remain untested. |
| AUTH2-04 | Failed replacement competing with successful mutations/global deletion/item deletion; early held-lock release as well as existing timeout exhaustion. |
| MEDIA-01 | Six canonical fixture formats, independently varied caps and CLI/API/dry-run outcomes; no arbitrary validity assumptions from codec padding. |
| MEDIA-02 | Independently generated MP4 and HEVC HEIF first imports, MIME and byte identity, including short delayed video frames through small/streamed paths. |
| MEDIA-03 | Image/video candidates, ambiguity, four orphan arrival orders, case/source isolation; video-first orphan preference is reported. |
| MEDIA-04 | Real2 GiB+65,536 and4 GiB+65,536-byte files. Generation, hashes and HTTP transfer use bounded chunks; both target copies contain actual bytes. |
| MEDIA-05 | Generated progressive JPEG/interlaced PNG/HEIF/4K HEVC plus existing real HEIC/NEF, measured at workers1/4/8 on two targets. Varied licensed camera corpus, three-target decoder matrix and maximum-decoder resource limits remain outstanding. |
| RUN-01 | Required-registration/report reconciliation and interrupted process-group checks; malformed/truncated/stale reports cannot produce green. This does not exhaust every OS signal at every child phase. |
| RUN-02 |10k model with1k mixed writes/tags/deletes/reads and four restarts, alongside cancellation/resource tests.100k catalogs, hours-long soak and cross-operation randomized concurrency remain outstanding. |
| RUN-03 | Clang/GCC local builds, representative ASan/UBSan and a manual self-hosted Linux [workflow](../../.github/workflows/e2e.yml) with no package-install steps. Hosted dispatch and macOS execution remain unverified. |

## Product changes supported by reproductions

1. **Late output errors:** small/streamed file storage now explicitly closes and checks the output before success. A failed root's partial file is cleaned as well as completed peer copies.
2. **Mutable streamed source:** each actual copied stream is hashed using the existing4 MiB buffer and compared with the previously computed ID. Changed bytes cannot be acknowledged under the old ID. This adds one SHA256 computation per target during the existing copy, with no extra disk-read pass or whole-file buffer.
3. **Short videos:** both MOV validators drain delayed decoder frames before rejecting a short H.264/HEVC clip. Generated two-frame4K HEVC and MP4 examples reproduce the issue and exercise the fix in small/streamed ingestion.

4. **Failed tag replacement versus deletion:** all five facade tag mutation methods now hold the existing write mutex across their complete operation and compensation, shared with ingest/deletion. The prior race left a new global tag on only one replica. A deterministic regression holds replica B's write lock, observes A's replacement commit, admits DELETE, and verifies deletion cannot invalidate compensation. It failed against the old binary before the fix; the complete row/byte oracle is retained.

## Open product findings

Passing characterization checks does **not** mean these behaviors are acceptable; it means the experiment completed and unrelated-content/restoration checks passed.

- Parent indexing and some compensation paths can leave `original_name` or companion rows different between targets.
- Cascade deletion failures can remove children before a failed parent deletion. A rejected child metadata deletion can still be followed by removal of its stored bytes. This is a data-integrity finding requiring a separate recovery/transaction design and regression gates.
- One-root unlink failures can leave unreferenced stored files. Partial sidecar relocation or failed companion updates can make acknowledged sidecars unservable; retrying an already-stored parent does not repair them.
- A duplicate parent imported under another path does not gain a second pairing key. A video-first orphan can stay attached to the video after an otherwise preferred image arrives.
- Existing-but-corrupt primary content can be served with200 and a hash-based ETag that no longer describes its bytes. An unreadable primary can return404 while a healthy secondary exists; a conditional request can still return304. Corruption-aware fallback is not implemented by this work.
- A failed item-table read can appear as metadata404 while checked list/stats routes report500. The per-replica commit-kill experiment leaves partial state until operator restoration.

The tests save/print per-target states and restore their disposable checkpoints before continuing. They do not silently repair product stores or hide findings behind an overall coverage percentage.

## Execution environment and records

Package installation is explicitly user-controlled. Nginx was installed by the user after its purpose was explained. Scripts launch a separate nginx process/config on owned high ports. The manual workflow requires an already-provisioned `phto-e2e` Linux runner with compiler/build/system-library dependencies, curl/Python/OpenSSL/ffmpeg/nginx, namespace capability and adequate disk; it installs none of them. Workflow YAML is parsed locally, but no remote workflow is dispatched.

ASan/UBSan uses a separate Clang build and representative library/auth/framing/concurrency checks. Leak detection is disabled for that run because external codec libraries retain allocations; the existing dedicated Valgrind check remains the leak-regression gate. The LD_PRELOAD fault helper and fixed-RSS performance checks are not part of this sanitizer selection.

Final compiler, sanitizer and strict-runner results are recorded below after integration. Earlier passes/failures are not substituted for the final configured selection.


### Final validation

- Clang21.1.8 Release: **69/69 passed**, zero skips,105.58 seconds with four CTest jobs after the tag/deletion fix.
- ASan+UBSan representative selection: **8/8 passed**,55.52 seconds; includes the145-case library binary, DB/MOV checks and auth/concurrency/framing/TLS scenarios.
- The deterministic sidecar/tag race regression passed three consecutive runs after failing against the original binary. Runner black-box checks include a descendant that ignores TERM.
- Touched C++ formatting, shell/embedded-Python syntax, fixture identities, lane-manifest reconciliation and local Markdown links were checked. Workflow YAML parses; hosted dispatch/macOS execution remain unverified.

- GCC15.2.0 Release: **69/69 passed**, zero skips,103.92 seconds with four CTest jobs, including the strengthened compensation/deletion regression.
- JUnit reports were independently checked for exact case counts and zero failed/skipped/error elements.
- Final strict smoke runner: **4/4 passed**, with exact selected/reported case reconciliation and zero skips.
