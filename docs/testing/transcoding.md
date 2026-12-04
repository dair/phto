# Testing: Transcoding (plan 0023, steps 1-11)

**Plan references**: [0023 TRANSCODING](../plan/0023.TRANSCODING.md) (design, steps 1-11) and [0027 TRANSCODING_TESTING](../plan/0027.TRANSCODING_TESTING.md) (test plan, TC-* items)
**Status**: images-first v1 complete, 2026-12-04. Video renditions, WebP/AVIF and colour conversion are not implemented, so they have no tests.
**Scope of this file**: overview and index. Each step has its own record with criteria, fixtures, rulings, mutation tables and gaps; this file does not repeat them.

## Per-step records

| Step | Subject | Record | Suite |
|---|---|---|---|
| 1 | Negotiation core (`negotiate()`, `Accept` parsing, parameter and extension parsing) | [transcode-negotiation.md](transcode-negotiation.md) | `transcode_tests` |
| 2 | Pixel primitives (`Resampler`, `Orientation`, `Exif`) | [transcode-pixels.md](transcode-pixels.md) | `transcode_tests` |
| 3 | JPEG and PNG codecs | [transcode-codecs.md](transcode-codecs.md) | `transcode_tests` |
| 4 | HEIC and NEF decoders | [transcode-heic-nef.md](transcode-heic-nef.md) | `transcode_tests` |
| 5 | Rendition pipeline, limits, memory estimates, fallback | [transcode-pipeline.md](transcode-pipeline.md) | `transcode_tests` |
| 6 | Derivative cache, admission, service, negative cache, `[transcode]` config | [transcode-service.md](transcode-service.md) | `transcode_tests`, `config_tests` |
| 7-8 | Renditions in the live server, eager thumbnails, `/capabilities`, metrics, drain | [transcode-server.md](transcode-server.md) | `server_transcode_test` |
| 9 | Signed media URLs | [transcode-media-urls.md](transcode-media-urls.md) | `auth_media_url_tests`, `server_media_url_test` |
| 10 | Library warm-up | [transcode-warm.md](transcode-warm.md) | `transcode_tests`, `server_warm_test` |
| 11 | Resource soak | [transcode-soak.md](transcode-soak.md) | `server_transcode_soak_test` |

All files are listed with their coverage figures in the [testing index](README.md).

## Suites, CTest names and lanes

Every test below is registered with CTest and run by the default build (`ctest --preset default -R '<name>'`). The live tests start their own `imagerd` and carry the CTest labels `e2e` plus their lane; `tools/e2e-required-tests.json` lists the required members of each lane for `python3 tools/run-e2e.py --lane <lane>`.

| CTest name | Kind | Size | Lane | Ports |
|---|---|---|---|---|
| `transcode_tests` | CPPUnit, one executable (`transcode/test/`) | 901 cases | default build | none |
| `config_tests` (transcode part) | CPPUnit | 32 cases (`TranscodeConfigParseTest` 13, `TranscodeConfigValidateTest` 19) | default build | none |
| `auth_media_url_tests` | CPPUnit | 50 cases | default build | none |
| `server_transcode_test` | shell, live `imagerd` | 875 checks (859 from step 7-8 plus 16 single-`Content-Type` checks added in step 11), about 42 s | `regression`, `all` | 20420-20439 |
| `server_media_url_test` | shell, live `imagerd`, real nginx for the log-format check | 236 checks, about 17 s | `regression`, `all` | 20440-20459 |
| `server_warm_test` | shell, live `imagerd` | 296 checks, about 34 s | `regression`, `all` | 20460-20479 |
| `server_transcode_soak_test` | shell + Python driver, live `imagerd`, resource soak | 50 assertions, two 80 s load phases, about 231 s (timeout 600 s) | `extended`, `all` | 20480-20499 |

The `transcode_tests` figure is the number of registered `CPPUNIT_TEST` entries in `transcode/test/` on 2026-12-04 (858 after step 6 plus 43 for step 10). The step records count new cases per step; they add up to fewer because the developers' smoke tests are not attributed to a step. Whole-suite run time is about 85 s.

Support programs used by the live tests, none of which links `transcode/` (the oracle must not share code with the code under test, plan 0027 section 3):

- `server/test/image_probe.cpp` reports format, size, components, baseline or progressive mode, 4:2:0 sampling, ICC bytes, and every JPEG marker and PNG chunk of a rendition.
- `server/test/image_make.cpp` writes the synthetic sources (asymmetric quadrants, EXIF orientations, GPS/XMP/COM markers, ICC split over APP2 chunks, RGBA).
- `server/test/soak_make.cpp` writes the photo-like sources of the soak; the driver is `test_transcode_soak.sh.in` with `transcode_soak_{main,client,daemon,fixtures}.py`.
- `transcode_genfixtures` and `transcode_measure` (`transcode/tools/`) are measurement tools, not tests. They produced the memory table in [DEPLOYMENT.md](../user/DEPLOYMENT.md#rendition-memory).

## Counts per step

"Cases" are CPPUnit cases, "checks" are assertions in a live shell test. Mutants are explained in the next section.

| Step | New cases / checks | Mutants (caught / total) |
|---|---|---|
| 1 Negotiation | 116 cases (124 with the developer's 8-case smoke test) | not run |
| 2 Pixels | 99 cases | not run |
| 3 Codecs | 115 cases | 7 / 7 |
| 4 HEIC and NEF | 197 cases | 13 / 14 (1 unobservable) |
| 5 Pipeline | 109 cases | 16 / 18 (2 equivalent) |
| 6 Cache, admission, service | 185 cases in `transcode_tests`, 32 in `config_tests` | 24 / 24 |
| 7-8 Server | 859 checks (875 with step 11's `Content-Type` checks) | 18 / 18 (3 gaps found and closed by new checks) |
| 9 Media URLs | 50 cases + 236 checks | 21 / 21 (plus variants 6a, 6b, 18b) |
| 10 Warm-up | 43 cases + 296 checks | 27 / 30 (3 equivalent) |
| 11 Soak | 50 assertions; 14 `Content-Type` checks added to `server_transcode_test` | not applicable |

## Mutation checks

Steps 3-10 each ran a mutation check: the developer injects small, tagged defects into the production code (a flipped comparison, a dropped check, a changed constant), the test writer builds and runs the suites, and the code is restored from backup. A mutant survives if no test fails. Totals, from the per-step records:

| Result | Count |
|---|---|
| Numbered mutants applied (steps 3-10) | 132 |
| Caught by at least one test | 126 |
| Equivalent or unobservable (no test can tell the mutant from the original) | 6 |
| Survived the first round and were then killed by a test added in response (included in the caught count) | 6 (step 7: mutants 15, 16a and 18; step 9: mutant 18; step 10: S5 and S15) |

The six equivalent or unobservable mutants:

- Step 4, mutant 14: libheif `strict_decoding` off. libheif/libde265 returned the same result for strict and non-strict decoding on every damage pattern tried.
- Step 5, mutants 4 and 15: fallback also on `OpenFailed`, and the poll at the start of `runRendition` removed. The retry fails identically, and the cancel check is sticky.
- Step 10, S6, W6, W12: wake and drain variants where `beginShutdown` already clears the queue.

Some step 9 mutants (4, 6a, 8) are killed only by the signer unit tests, and M9-M21 only by the live test. Both levels are needed.

Steps 1 and 2 have no recorded mutation check. Their suites have broad table and property coverage, but nothing shows that a changed constant would fail them.

## Sanitizers

Run by the team lead at every step's verification (separate build trees, clang), in addition to the normal clang
and gcc `-Werror` builds:

| Sanitizer | Build | Selection | Result |
|---|---|---|---|
| ASan + UBSan (LSan on) | `build-asan/` (`-fsanitize=address,undefined`) | `transcode_tests` every step; `config_tests` (steps 6–7); `auth_media_url_tests` (step 9) | Clean. LSan suppresses only `libx265` (`transcode/test/lsan.supp`): x265 leaks one block per encoder inside the HEIC *fixture* encoder; production never encodes HEVC. |
| TSan | `build-tsan/` (`-fsanitize=thread -O1`) | `transcode_tests` at steps 6, 7 and 10 (858–901 cases, incl. admission, single-flight, cache accounting, shutdown, warm queue) | Clean for our code. Exactly one report per run: a write/write race inside `libheif.so.1` between its own tile-decoding threads (`memcpy` vs `operator new[]`), during `HeicDecodeTest::testCommittedIphonePrimaryMatchesLibheif` (48-tile grid). libheif is not TSan-instrumented, so its internal synchronisation is invisible; no frame is in `transcode/` or `server/`. |
| Valgrind memcheck | `build-verify/` | `transcode_tests` at step 4 | No errors with a non-x265 frame (all 756 contexts are inside the x265 fixture encoder's SIMD code). |

The soak itself ([transcode-soak.md](transcode-soak.md)) runs against the normal build.

## Known gaps

Collected from the per-step records. Each item names its source; the step record has the detail.

**Real-file corpus** (the committed fixtures are one iPhone HEIC, one D40 NEF, one JPEG, one PNG)

- No NEF with a flip other than 0, none whose embedded preview is unusable, and no 45 MP raw. The flip transform, the 90 % preview rule and `half_size` / full demosaic as the *selected* path are proven through the selection seam or by forcing the path, not on an undamaged real file. The 45 MP memory figures in DEPLOYMENT.md are extrapolated from a 6 MP file. ([heic-nef](transcode-heic-nef.md), [pipeline](transcode-pipeline.md))
- The real HEIC has only a thumbnail below 512 px; the "qualifying thumbnail" branch is proven on generated files. No real HEIC with `nclx`-only wide gamut, alpha, HDR, 10-bit, or an `irot`/`imir` other than the iPhone's. ([heic-nef](transcode-heic-nef.md), [pipeline](transcode-pipeline.md))
- HEIC orientation over HTTP is checked for self-consistency across presets, not against independent ground truth; the NEF preview-or-LibRaw choice is not observable over HTTP. `nclx`-only wide-gamut HEIC and `phto_transcode_untagged_wide_gamut_total` have no live fixture. ([server](transcode-server.md))

**Decoder behaviour**

- Random damage inside an HEVC slice decodes without error or warning in libheif/libde265, in strict mode too, so "corrupt payload gives `Corrupt`" is asserted only for truncation, destroyed stream starts and zeroed payloads. The same limit applies at ingest. ([heic-nef](transcode-heic-nef.md))
- Not covered: 12-bit JPEG, arithmetic-coded JPEG, 16-bit PNG with `sBIT`, `gAMA`/`cHRM`, truncation that removes only EOI/IEND. `OutOfMemory` and pixel-buffer `InvalidArgument` mapping needs fault injection. Linear-light filtering is out of scope, so the gamma darkening is not pinned. ([codecs](transcode-codecs.md), [pixels](transcode-pixels.md), [pipeline](transcode-pipeline.md))
- Limits are not asserted on the NEF preview path or on a HEIC thumbnail whose size lies between the pixel limit and the primary size. ([heic-nef](transcode-heic-nef.md))
- A grid HEIC ignores the one-decoding-thread cap (51 threads measured for the 48-tile fixture), and TSan reports inside libheif's tile threads. This is a library property, recorded in plan 0023 section 8.2, not a test result.

**Cache and faults**

- No live fault journeys: ENOSPC and write/sync/rename failures, SIGKILL during publish, and eviction or deletion during an open transfer are covered by unit seams only. Offline-delete and delete-versus-publish races (plan 0023 section 7.4) are not exercised. ([server](transcode-server.md), [service](transcode-service.md))
- Power-loss durability of `fdatasync` + `rename` cannot be tested; the write, sync, rename order and invisibility until rename are. Valid-looking but truncated cache files are trusted on read by design and not pinned beyond "only a regular file is a hit". ([service](transcode-service.md))
- "No eviction before the startup scan ends" and `shutdown(deadline)` returning false for a job that never returns are not directly observable. A non-empty directory tree at a derivative path is not asserted. ([service](transcode-service.md))

**HTTP and concurrency**

- A `Range` above the 8 MiB cap on a derivative is not covered (no large output without a large fixture); it is covered for originals by `server_content_test`. `HEAD` answers `Content-Length: 0` (Crow, pre-existing), so it is judged by status, headers and empty body. ([server](transcode-server.md))
- Client disconnect during generation, queue-overflow drops with lazy recovery over HTTP, and forced exit `3` with a stuck job are unit-tested or not tested; the live drain test covers the exit-`0` path. A request starting after the drain begins belongs to `server_drain_test`. ([server](transcode-server.md))
- A blocked Crow worker can stall other connections pinned to its `io_context` (plan 0023 section 8.3); the probes retry on new connections, and the behaviour is not asserted as a requirement. ([server](transcode-server.md))
- Follower accounting on metrics (a follower of a successful flight counts as `miss`) is covered through scripted single calls, not with concurrent followers. ([service](transcode-service.md))

**Media URLs and warm-up**

- Constant-time comparison is not observable (reviewed in code, `CRYPTO_memcmp` over the 22 characters). Three signer mutants (generation, bucket floor, `\n` check) survive the live test and die only in the unit tests. ([media-urls](transcode-media-urls.md))
- Secret rotation is tested as "a different daemon with a different secret", not on one running daemon. Percent-encoded ids and logins, repeated `Accept` fields and `exp` at a bucket edge on a live clock are left to the open contract questions of plan 0027 section 7. No test runs many media-URL reads while a user is being disabled. The Caddy log snippet is untested (no Caddy installed). ([media-urls](transcode-media-urls.md))
- Warm-up: no nginx-fronted run; items added or deleted while the run pages through the library are not exercised; `?size=THUMB` (case) is not pinned. ([warm](transcode-warm.md))
- Browser execution (`<img>`, `srcset`, `<video>` with no Bearer header, refresh after expiry) has not been done; the protocol-shaped tests do not substitute for it (0027 TC-E14).

**Soak** ([transcode-soak.md](transcode-soak.md))

- No one-hour run (TC-R03), no real 45 MP NEF, no 10/16-bit HEIC. The 500 and negative-cache paths are not part of the soak (covered by `server_transcode_test`). Crow logs `uncaught exception: write: Broken pipe` for each aborted client, and the PNG validator warns `libpng IDAT: Too much image data` on Adam7 uploads; both are noise, not defects. The thread peak (130-141) is recorded, not a target: it reflects one decoder thread per tile of the 48-tile iPhone HEIC.

**Test hygiene**

- Two timed sleeps remain in `server_transcode_test`: 3 s in the eager "nothing is enqueued" check and 0.4 s before SIGTERM so the admission waiter is queued. ([server](transcode-server.md))
- Safari's `Accept` string in the negotiation tests is a reconstruction (explicit `image/heic` before `image/*`), not a verbatim capture; `q` ranking is intentionally untested because `q` only gates acceptability. ([negotiation](transcode-negotiation.md))

## Mapping to plan 0027

Status as of 2026-12-04: **implemented** means the item's required oracle exists and passes; **partly** means a documented part is missing; **open** means no test.

### Negotiation and unit gates

| TC item | Status | Where / what is missing |
|---|---|---|
| TC-N01 Parser bounds exactly | Partly | Hostile sizes (1 MiB header, 100 000 elements, 200 kB tokens) are tested ([negotiation](transcode-negotiation.md)); the exact 8191/8192/8193, 31/32/33 boundaries are not |
| TC-N02 Generated headers against a reference evaluator | Open | The 60-row table is hand-written; no generator or independent evaluator |
| TC-N03 Properties | Partly | Each property is asserted with examples (explicit format ignores `Accept`, thumb/preview never original, wildcards never HEIC/NEF, 400 before 415 before 406, exact `Vary`); not as generated properties |
| TC-N04 Mutation corpus and fuzz target | Partly | Hostile-input cases exist and run under the sanitizers; no systematic mutation corpus, no fuzz target |
| TC-U01 Orientation and EXIF | Implemented | [pixels](transcode-pixels.md) |
| TC-U02 Box and Lanczos, streaming, alpha | Implemented | [pixels](transcode-pixels.md) |
| TC-U03 JPEG and PNG codecs | Implemented | [codecs](transcode-codecs.md); gaps above |
| TC-U04 HEIC and NEF path selection | Implemented | [heic-nef](transcode-heic-nef.md); real-file branches that the corpus lacks stay unverified, as 0027 requires |
| TC-U05 Probe, caps, estimates, reservations | Implemented | [pipeline](transcode-pipeline.md) |
| TC-U06 Cache | Implemented | [service](transcode-service.md); injected clock and I/O |
| TC-U07 Admission and single flight | Implemented | [service](transcode-service.md) |
| TC-U08 Negative cache | Implemented | [service](transcode-service.md); injected clock |
| TC-U09 Config | Implemented | [service](transcode-service.md) (`config_tests`) and the startup-error section of `server_transcode_test` |

### Live server

| TC item | Status | Where / what is missing |
|---|---|---|
| TC-E01 Upload, all presets and formats, byte-identical originals | Implemented | `server_transcode_test` |
| TC-E02 Negotiation matrix, disabled mode, `/capabilities` | Implemented | `server_transcode_test` |
| TC-E03 Cold/warm, 304 without generation, HEAD | Implemented | `server_transcode_test` |
| TC-E04 Range on derivatives, keep-alive framing | Partly | No request above the 8 MiB cap on a derivative |
| TC-E05 Cache across restart, purge on delete, orphans | Partly | Restart reuse, exact purge and failed-delete cases are tested; offline delete and delete/publish races are not |
| TC-E06 Concurrency, 503, single flight | Partly | Live: 503 with `Retry-After: 2` for a different key, one job for a follower, gauges return to 0; the barrier-held N-reader, memory-versus-slot, FIFO and follower-timeout cases are unit tests |
| TC-E07 Cache write faults | Open | Unit seams only; no live ENOSPC or rename failure |
| TC-E08 Crash and eviction faults | Partly | Restart sweeps `tmp/` and old revisions; SIGKILL at a publish barrier and eviction during a transfer are not live-tested; corrupt source gives 500 and is negative-cached |
| TC-E09 Drain and lifecycle | Partly | Drain with a running transcode (200, queued 503, exit 0) and eager/warm cancellation; exit `3` with a held job and client disconnect are not live-tested |
| TC-E10 Eager thumbnails and warm-up | Partly | Eager thumbnails and the whole warm-up API, backpressure, cancel, priority and drain are tested ([warm](transcode-warm.md)); queue-overflow drops over HTTP are unit-only |
| TC-E11 Media URLs: use and scope | Implemented | `server_media_url_test`, `auth_media_url_tests` |
| TC-E12 Media URLs: revocation, TTL, log leakage | Implemented | Same; rotation tested across daemons, not live (see gaps) |
| TC-E13 Metrics and gauges | Implemented | Distributed over `server_transcode_test`, `server_media_url_test` and `server_warm_test` |
| TC-E14 nginx, TLS, browser smoke | Partly | The documented query-free nginx `log_format` is tested against a real nginx ([media-urls](transcode-media-urls.md)); negotiation, 304 and Range through the proxy, TLS and the manual browser smoke are open |

### Resources

| TC item | Status | Where / what is missing |
|---|---|---|
| TC-R01 Memory and thread measurement | Implemented | `transcode_measure`; table in [DEPLOYMENT.md](../user/DEPLOYMENT.md#rendition-memory). The 45 MP NEF rows are extrapolated; 10/16-bit HEIC, rotated sources and 4:4:4 progressive JPEG are not measured |
| TC-R02 Soak (extended) | Implemented | `server_transcode_soak_test`, [transcode-soak.md](transcode-soak.md): 72 distinct sources, two identical 80 s phases of 6 clients plus a 12-client burst, 304/hit/aborted-client traffic, warm-up, eviction at a 150 MB cap, purge, and a final drain with cold HEIC/NEF jobs in flight (exit 0). Three runs: `VmHWM` 437, 462 and 443 MiB against a derived bound of 1477 MiB; reserved memory peak 346-424 MiB of 1024; `running` at most 2 and `waiting` at most 4; no `500`. Settled RSS is 327 MiB in both phases (allocator retention, not growth); FDs return to the baseline 48; threads settle at 36 (baseline 24 plus a 12-thread libgomp pool) and peak at 130-141 during grid HEIC decodes |
| TC-R03 One-hour repeat, large-catalog warm-up (P1) | Open | Deferred; the opt-in `soak` lane has no transcoding owner |

The contract questions of 0027 section 7 were settled by the implementation for media-URL lifetime (bucket `min(6 h, ttl/4)`, validity window, revocation on recreation and password change, plan 0023 section 6), the warm-up API (section 8.3) and timeout mapping (job timeout is `Failed`/500, admission wait expiry is 503). Still open: percent-encoded ids and logins, repeated `Accept` fields, and a policy for valid-looking but corrupt cached output (trusted on read).
