# Testing: Transcode resource soak (plan 0023 step 11)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §8.1–§8.3, §11 ("E2E resource"), §12 step 11; `docs/plan/0027.TRANSCODING_TESTING.md` §6 (TC-R02), §8
**Status**: complete for TC-R02 (TC-R01 is the step 5 measurement; TC-R03, the one-hour repeat, stays open, see gaps)
**Coverage**: 8/8 acceptance criteria covered (table below)
**CTest**: `server_transcode_soak_test`, labels `e2e;extended`, timeout 600 s, exit 77 without python3 or Linux `/proc`, fixture `e2e_corpus`; lane `extended` (and `all`) in `tools/e2e-required-tests.json`. About 230 s (two load phases of 80 s). Port 20480 of the 20480–20499 block.

## What it does

One `imagerd` with `[transcode]` at the default limits (`max_concurrent = 2`, `max_waiting = 4`, `max_memory_mb = 1024`, `eager_thumbnails = true`, `job_timeout_ms = 30000`; only `cache_max_mb = 150`, so eviction runs, and `[server].threads = 12`), started with `OMP_NUM_THREADS=2` as the DEPLOYMENT.md systemd unit sets it and without `MALLOC_ARENA_MAX` (the daemon's own cap applies). Two identical load phases, each:

1. **72 distinct sources** (nonce in a JPEG COM segment, a PNG tEXt chunk, or trailing bytes after HEIC/NEF, so every source has its own content id and every cold request really decodes): 26 baseline JPEG from 0.5 MP to 24 MP (four at 24 MP), 5 progressive JPEG (12 and 24 MP), 7 RGB PNG (6 MP, 3 MP, one 24 MP), 6 Adam7 RGBA PNG (3 and 12 MP), 10 variants of the committed iPhone `valid.heic` (48-tile grid), 4 generated 12/6 MP HEIC, 8 variants of the committed `valid.nef`, 6 **damaged-preview** NEF. 40 % are uploaded before the load, the rest by two upload threads while it runs (eager thumbnails of the uploads compete with the requests).
2. **6 client threads for 80 s**: cold requests (every key of a source once: `thumb`/`preview` in the native and the other format, `full` cross-format or HEIC/NEF to JPEG), 12 % `If-None-Match` revalidations (must be `304`, empty body), 14 % repeats of an already served key (a cache hit unless evicted; must be byte-identical to the first answer), 3 % clients that send the request and close the socket without reading. `format=auto` requests send a browser `Accept` half of the time.
3. A **warm-up** at 40 % of the phase (`thumb` in phase 1, `preview` in phase 2; a run still going after 20 s past the load is cancelled with `DELETE`), and a **burst** of 12 extra clients for 8 s at 65 % (more waiters than the queue holds, so `503` is expected).
4. Stop, wait until `running = waiting = 0` for three polls, 10 s idle, take the **settled** sample, then delete every item of the phase (purge) and check the cache.

After phase 2: **drain with work in flight** (8 fresh HEIC/NEF sources, 6 cold `preview` requests, `SIGTERM` 0.3 s later, exit code must be 0). Throughout, a sampler reads `/proc/<pid>/status` (VmRSS, VmHWM, Threads) and `/proc/<pid>/fd` every 0.25 s and `/stats` (`running`, `waiting`, `reserved_bytes`, `cache_bytes`) every second.

**Independence.** Fixtures: `soak_make` (libjpeg/libpng/libheif only, photo-like noise per seed, rows streamed) plus the committed fixtures; the NEF damage is computed by Python (a marker walk finds every embedded JPEG, 64 zero bytes in the middle of each). Every answer is judged by Python byte parsing (magic, complete trailer, SOF/IHDR long edge against the value computed from the generator parameters, ±2 px) and every 9th by a full decode with `image_probe`. Nothing from `server/` or `transcode/` is used.

**Damaged NEF.** Checked offline with `transcode_measure` before use: thumb -> `NefHalfSize` (both previews damaged), preview and full -> `NefFull`, `fellBack=1`. In the soak `full` of a damaged NEF must come back **3039 px** wide (the demosaic), not 3008 (the embedded preview), so every such answer proves the LibRaw fallback ran.

## Bounds and their derivation

| Quantity | Bound | Derivation |
|---|---|---|
| Peak RSS (`VmHWM` at the end) | `baseline + max_memory_mb + margin` = 37 + 1024 + 416 = **1477 MiB** | The admission budget caps the memory estimated for all running jobs together (`reserved_bytes <= 1024 MiB`, asserted); measured decoders stay below their estimates (DEPLOYMENT.md "Rendition memory", ratio 1.05–2.6). Margin = 224 MiB for validator decodes of two concurrent uploads (2 x 80 MiB per 12 MP HEIC, DEPLOYMENT.md "Memory and malloc arenas", plus 64 MiB for a NEF/PNG upload) + 192 MiB glibc arena retention and fragmentation. |
| Reserved memory / slots / queue | `reserved_bytes <= 1024 MiB`, `running <= 2`, `waiting <= 4` | Configured limits, read from `/stats` while the load runs. |
| FD count after the load | baseline + 4 (measured: equal, 48) | Each request holds a socket and a cache/source file only while it runs. |
| Thread count after the load | baseline + 16 (measured +12: 36 against 24) | libgomp keeps the idle team member of every thread that ran a LibRaw job: `threads x (OMP_NUM_THREADS - 1) = 12` plus 4 slack. This is a pool, not a leak: phase 2 settles at exactly the phase 1 value (`<= +2` asserted). |
| Thread peak | sanity limit 220 (measured 130–141), **recorded, not a target** | A grid HEIC decode starts one decoder thread per tile (51 for `valid.heic`, plan §8.2); two concurrent jobs plus the settled pool is about 24 + 2 x 51 + 12. The limit only catches unbounded growth. |
| Plateau | settled RSS of phase 2 <= phase 1 + 48 MiB; `VmHWM` <= + 96 MiB; FDs and threads <= + 2 | Distinguishes allocator retention (settled RSS about 327 MiB against a 37 MiB baseline, identical in both phases) from growth. |

## Test inventory (50 assertions per run)

| Group | Assertions | Criteria |
|---|---|---|
| Response judge self-check | accepts a complete JPEG/PNG; rejects truncation, wrong type, wrong long edge | all |
| Per phase (x2) | every response is a valid image of the expected type and size, `304`, `503` with `Retry-After: 2`, and never `500`; all 72 uploads `201` with the right id; all 72 deletes `204`; renditions served >= 1.5 per load second; `304` >= 5; byte-identical repeats >= 5; sampled decodes by `image_probe`; aborted requests exercised; warm-up ended `done` or `cancelled`; no derivative write failure; delete purges every derivative (0 files left); `tmp/` empty; idle after the load | C1–C5, C7 |
| Resource series | `VmHWM` bound; `reserved_bytes`, `running`, `waiting` limits; every sample succeeded; FDs and threads back to baseline after each phase; thread peak bounded; FDs/threads do not grow between phases; settled RSS and `VmHWM` plateau | C1, C2, C3 |
| Daemon log | only known lines (startup banner, client-went-away write errors, drain lines; the former libpng Adam7 validator warning was removed once the validators were fixed, so its return now fails the soak); anything else fails | C4 |
| Drain | in-flight requests end 200/503/closed; exit code 0 | C6 |

Acceptance criteria: C1 peak RSS bounded; C2 FDs and threads return to baseline; C3 RSS does not keep growing across phases; C4 no 500 and every answer valid (and no unexpected daemon log line); C5 mixed thumb/preview/full with distinct keys, 304 and cache-hit traffic, a warm-up, eviction and aborted clients; C6 drain with work in flight exits 0; C7 NEF LibRaw paths (damaged preview) really taken; C8 the thread peak of grid HEIC is measured and recorded.

## Measured series (clang build, 8 cores, 12 GiB; three consecutive runs agree)

Baseline after start and login: RSS 37 MiB, 24 threads, 48 FDs.

| | Phase 1 | Phase 2 |
|---|---|---|
| 200 / 304 / 503 / aborted | 325 / 56 / 45 / 20 | 329 / 47 / 42 / 10 |
| Jobs run / evictions (this phase) | 328 / 150 | 370 / 196 |
| Server counters: miss / hit / not_modified / busy | 288 / 56 / 56 / 46 | 302 / 35 / 47 / 44 |
| Body bytes served | 380 MB | 361 MB |
| Peak RSS sampled | 408 MiB | 416 MiB |
| `VmHWM` (cumulative) | 433 MiB | 443 MiB |
| Settled (10 s idle): RSS / threads / FDs | 327 MiB / 36 / 49 | 327 MiB / 36 / 48 |
| Peak threads / FDs | 130 / 83 | 133 / 76 |
| Warm-up | thumb, `done`, 72 scanned, 72 skipped (the eager worker had already made every thumb) | preview, `cancelled`, 11 generated, 37 skipped |
| Cache after the phase / after deleting its items | 153 MB, 178 files / 0 files | 153 MB, 174 files / 0 files |

Three runs (end-of-run `VmHWM` 437, 462, 443 MiB) against the bound of 1477 MiB; peak reserved memory 346, 346, 424 MiB against 1024 MiB; `running` 2, `waiting` 4 in all; peak threads 133, 141, 133; peak FDs 79, 79, 83; no `500`. The settled RSS of about 327 MiB (340 MiB in the second run) is the glibc arenas keeping their high-water mark (arena cap 2), not growth: both phases settle at the same value, and the baseline stays 37 MiB because nothing has been decoded yet. Third run, max RSS per 10 s in MiB: 342, 322, 358, 401, 366, 399, 389, 366, 408, 327 (phase 1), 372, 354, 369, 409, 389, 399, 416, 406, 415, 362, 372, 327 (phase 2). Threads in the same run sit at 80–135 under load (grid HEIC tiles) and fall to 36 in the idle gap between the phases and at the end, FDs from 83 to 49.

Latency under the 6-client load, mean seconds of the cold requests that were answered `200` (they include the wait for a slot): 1.0–3.4 s; slowest single answers 6–9 s (never a timeout; the job timeout is 30 s, the wait timeout 10 s).

## Findings

1. **`POST /auth/login` and `GET /auth/me` sent `Content-Type` twice** (`add_header` after a `wvalue` body that already set it). Found by the new assertion in `server_transcode_test` ("exactly one Content-Type" on 401/404/400/406/415 errors and on JSON 200s, counted with `curl -D -`); fixed with `set_header` in `server/AuthRoutes.cpp`.
2. The soak daemon logs `[ERROR] An uncaught exception occurred: write: Broken pipe` (or `asio.system:32 - happened while sending buffers`) for every client that disconnects before the response is written (22–27 per run). Crow's own noise: no leak, no thread or FD growth.
3. The PNG validator prints `libpng warning: IDAT: Too much image data` for every Adam7 upload (12 per run, the uploads still succeed; `transcode_measure` decodes the same files without a warning, so only the validator reads interlaced files differently). Pre-existing; the log scan lists it as a known line. **Fixed 2026-12-04:** both PNG validators now use interlace handling and read every pass; see [png-adam7.md](png-adam7.md).
4. No leak, no unbounded growth, no `500` on a valid or damaged-preview source.

## Known gaps

- Time: 2 x 80 s. A one-hour repeat (TC-R03) is not registered; the `soak` lane stays reserved for it.
- No real 45 MP NEF (the table rows stay extrapolated): the NEF load uses the 6 MP D40 file. No 10/16-bit HEIC, no rotated 4:4:4 progressive JPEG.
- HEIC variants share two pixel contents (the iPhone file and two generated ones); NEF variants one raw. Distinct keys, not distinct decoder inputs. JPEG and PNG sources do differ in pixels (seed per base).
- About two thirds of the requests the server counts are misses (288 and 302 per phase against 56 and 35 hits and 56 and 47 `304`); the eager worker pre-generates the `thumb` of every upload, so a `thumb` miss can join an eager job instead of decoding.
- Throughput is not asserted (no latency bound before a recorded host exists, plan 0027 TC-R03).
- Client abort is a plain socket close shortly after the request; no half-written upload.
- The run depends on glibc malloc arena behaviour (`/proc` figures); other allocators would need new bounds.
- A source with a decoder failure (`500`, negative cache) is not part of the soak (covered by `server_transcode_test`, `server_warm_test`); the `damaged` flag of an item exists for it but no item sets it.

## Progress Log

- **2026-12-04**: `soak_make`, four Python modules (`transcode_soak_{main,client,daemon,fixtures}.py`), `test_transcode_soak.sh.in` and the CMake registration written. First run: test-side fixes only (content-type naming, NEF damage located by a marker walk because the first heuristic hit the raw data, lowered `100 KB` run threshold so the small preview is damaged too, daemon drain lines added to the known log lines). Three full runs of 231–233 s green. Lanes: soak added to `extended` and `all`; `server_media_url_test` and `server_warm_test` added to `all` (they were in `regression` only); `server_e2e_runner_test` and `server_fixture_manifest_test` pass. `server_transcode_test` gained the Content-Type check (873 passed, then 2 failures that found finding 1).
