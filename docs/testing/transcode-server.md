# Testing: Transcoding in the Live Server (plan 0023 step 7)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §5, §7.6, §8.3, §9, §10, §11 (live server row), §12 step 7;
`docs/plan/0027.TRANSCODING_TESTING.md` §3 (independent checks), §5 (TC-E01–E05, E06/E09/E10 in part, E13)
**Status**: complete for step 7 (gaps below; media URLs and warm-up belong to steps 9–10)
**Coverage**: 9 of 9 step-7 criteria covered (originals, negotiation, derivative content, caching/304/Range, errors, purge, restart/startup, drain, eager) plus `/capabilities`, `/stats`, `/metrics`
**CTest**: `server_transcode_test` (ports 20420–20429 of the 20420–20439 block), labels `e2e;regression`, about 41 s,
**875 checks** (859 from steps 7–8 plus 16 single-`Content-Type` checks added in step 11) in one script. Registered in `tools/e2e-required-tests.json` lanes `regression` and `all`.

## Method

- **Independent oracle (0027 §3).** `server/test/image_probe.cpp` (libjpeg/libpng only, no `transcode/` code) reports
  format, size, components, baseline/progressive, 4:2:0 sampling, ICC length/hash/bytes, a full JPEG marker walk and
  PNG chunk walk (`metadata=` lists any APP1/XMP/COM/tEXt/zTXt/iTXt/eXIf/tIME) and mean colours of image regions.
  `server/test/image_make.cpp` writes the synthetic sources: four-colour quadrants (so orientation is observable),
  EXIF orientation 3/6 in both byte orders, GPS, XMP, COM, PNG tEXt/eXIf, RGBA with a transparent quadrant, a valid
  generated ICC profile (also split over 100/200-byte APP2 chunks). Planted strings (`PhtoTestCam`, `PhtoXmpMarker`,
  `PhtoComment`, `PhtoTextMarker`) are also searched in the output bytes. The HEIC ICC is extracted by an independent
  ISO-BMFF scan of the fixture.
- **Fixtures.** Committed JPEG/PNG/HEIC (4032x3024 primary, `irot=3` so upright 3024x4032, Display P3 ICC)/NEF/MOV/AAE,
  plus generated sources. Damage for the 500 scenario: valid fixtures are ingested, then the stored payload in the test
  store is overwritten (signature kept, rest 0xAA) before any request, as 0027 §3 requires.
- **Structure.** `test_transcode.sh.in` (setup, originals, negotiation, caching) sources
  `transcode_lib.sh.in` (helpers), `transcode_pixels.sh.in`, `transcode_ops.sh.in` (daemon-A sections) and
  `transcode_live.sh.in` (other daemons). Daemon A runs with eager thumbnails off so cold misses are deterministic.
- **Deterministic 503/drain.** `max_concurrent=1`, `max_waiting=0` (drain: `max_waiting=1`). The slow job is the real
  12 MP HEIC fixture at `size=full&format=png` (about 2.5 s). The test polls `phto_transcode_running` until it reads 1,
  then sends the probes back to back on one keep-alive connection. An attempt counts only when both probes returned 503
  (a 503 proves the slot was busy when decided); otherwise the next key is tried, and a test that never holds the slot
  fails. Probes are retried on new connections because a Crow worker blocked by a job also stalls connections pinned
  to its io_context (0023 §8.3, observed here). Single flight is asserted per key through
  `phto_transcode_duration_seconds_count{source=heic,size}` (+1), since stalled probes may run their own jobs later.

## Test Inventory (875 checks; the step-11 `Content-Type` checks are listed in transcode-soak.md)

| Section | Checks | Criteria |
|---|---|---|
| Upload of all fixtures; cache empty after upload with eager off | 16 | setup |
| Originals (JPEG, PNG, MOV, AAE, HEIC explicit Accept/`format=original`, NEF, same-format explicit): bytes identical, ETag `"<id>"`, **new** `Cache-Control: private, max-age=31536000, immutable`, Accept-Ranges, Vary only when Accept consulted; EXIF/XMP/COM kept in originals; Range 206 | 64 | TC-E01/E02, §7.6 |
| Negotiation matrix over HTTP (browser/Safari Accept, wildcard never HEIC/NEF, `image/heif`, `q=0` specificity, malformed sibling, empty Accept, explicit format beats Accept, preset+format ETags, Vary) | ~110 | TC-E02 |
| Error matrix: 400 (case/space/empty/unknown, `format=original` + size), 406, 415 (video, AAE), 400 before 415 before 406, JSON envelope codes, generates nothing (`jobs_run` unchanged) | ~56 | TC-E02 |
| Auth: 401 without/invalid token before parameter validation, no decode, no cache file; 404 unknown id | 8 | §9 |
| Cold/warm: 304 without generation (jobs, misses, cache files unchanged, empty body, ETag, Cache-Control, Vary), miss then hit, mode 0640, cache file == body, `tmp/` empty, weak/list/`*` If-None-Match, cross-representation ETags do not match, original 304 counted, HEAD headers/empty body, Range 0-99/suffix/open/416, Range on a cold derivative, 304/206/200 on one connection | ~45 | TC-E03/E04 |
| Pixels and metadata per source: EXIF 6 and big-endian 3 (upright quadrants, ICC in chunks), PNG RGBA with eXIf orientation (alpha kept; JPEG output composited on white), 2600x1800 downscale to 512/2048, small images never upscaled, baseline thumb vs progressive preview, 4:2:0, no EXIF/XMP/COM/tEXt/eXIf, ICC byte-identical (JPEG, PNG, HEIC), HEIC thumb/preview/full and NEF thumb/preview/full self-consistent (orientation applied once) | ~130 | TC-E01 |
| DELETE purges exactly that id (3 files), keeps neighbours; failed DELETE (404) purges nothing; 404 afterwards | 14 | TC-E05 |
| 500 for a damaged stored JPEG and PNG: JSON `Internal`, repeat = no new job, nothing published, original still byte-identical, other rendition also 500 | 20 | §9 |
| `/capabilities`: 401, 200 for a regular user, exact fields | 8 | §9 |
| `/stats` `transcode` section (admin only), `/metrics` families, 24 request series with fixed `{size,result}`, histogram labels from fixed sets, no ids/logins, stats == metrics, counters, idle gauges, cache inventory (files and bytes vs filesystem) | ~45 | TC-E13 |
| Restart: SIGTERM exit 0, `tmp/` leftovers and `r0/` swept, current files kept, served as a hit without a job | 9 | TC-E05/E08 |
| Transcoding disabled (explicit and absent section): 406 for derivatives incl. Vary, originals/HEIC explicit still served, 415 before 406, 400 before 406, `/capabilities` and `/stats` say disabled | 26 | §9 |
| Startup errors (exit 2 + diagnostic): cache_dir inside/equal/through a symlink to a target root, missing, a file, absent, threads constraint, `max_concurrent=0`; boundary `max_concurrent+max_waiting = threads-1` starts | 19 | §10 |
| Eager thumbnails: JPEG/PNG/HEIC thumbs appear without a GET, queue/job counts, none for MOV/AAE, first GET is a hit, duplicate and invalid uploads enqueue nothing | 17 | §8.3 |
| 413: pixel cap (4.7 MP JPEG, 12 MP HEIC, 6 MP NEF, repeated key) and memory budget (`max_memory_mb=1`), counted, nothing published, originals unaffected | 20 | §8.1 |
| 503 + single flight: different keys refused with `Retry-After: 2`, hits/originals/health still served, follower shares the leader's bytes with one job, gauges return to 0, busy counted and not failed, key succeeds afterwards | 19 | TC-E06 |
| Drain with a running transcode: 200 and a complete PNG equal to the cache file, queued request 503 + `Retry-After: 2`, exit 0, no partial files | 10 | TC-E09 |

`transcode_tests` also gained two cases and one changed case (`ServiceShutdownTest`: `beginShutdown()` is the soft stop, a
running interactive job survives it and publishes, new generation after it is refused while hits are served;
`shutdown()` is the hard cancel).

**Compatibility contract (2026-12-04, team-lead).** With no `size` and no `format` every source gets the stored
original and `Accept` is not consulted (no `Vary`): the pre-0023 plain GET. Negotiation applies only when `size` or
`format` is present. The originals section checks plain GETs of JPEG/PNG/HEIC/NEF byte-identical with six Accept
variants (none, `*/*`, `image/png`, `text/html`, `image/heic`, `image/webp`), the negotiation matrix uses `?size=full`
where it exercises Accept, and the disabled configs also serve plain HEIC/NEF originals (explicit `?size=full` HEIC
gives 406). `?size=full` and `?format=auto` keep `Vary: Accept`.

## Mutation check (18 mutants, run by t7-dev in `server/`, one build/run per round)

| # | Mutant | Caught by |
|---|---|---|
| 1 | 304 still calls the service (run alone) | "304 without generation: jobs_run unchanged / no cache file / cache_files unchanged", "miss counted" |
| 2 | derivative ETag without `.r1` | "neg … ETag", "derivative ETag" |
| 3 | no Vary on derivatives | "neg … Vary: Accept" |
| 4 | Busy → 500 | "busy: … 503" |
| 5 | no purge on delete | "DELETE purged …", "cache_files dropped by exactly 3" |
| 6 | Cache-Control `private, immutable` | "original …: Cache-Control with max-age", "derivative Cache-Control" |
| 7 | `/capabilities` without auth | "/capabilities without token → 401" |
| 8 | `Retry-After: 5` | busy and drain `Retry-After 2` checks |
| 9 | disabled → 404 instead of 406 | "explicit/no-section: … → 406" |
| 10 | no eager enqueue | "eager: … thumb appears without any GET" and follow-ons |
| 11 | eager enqueue for duplicates | "eager: duplicate/invalid uploads enqueued nothing" |
| 12 | TooLarge → 500 | all "…: 413" checks |
| 13 | `transcode` in non-admin `/stats` | "/stats for a regular user has no transcode section" |
| 14 | `validateTranscode` removed | startup exit-2 checks (range case caught by `loadConfig` itself) |
| 15 | strict If-None-Match | "weak match → 304", and (added) "If-None-Match: * … → 304" |
| 16 | 304 counted as `original` | "304 counted as not_modified", "original 304 is counted as full/not_modified" |
| 17 | 415 not counted | "counted: unsupported >= 5" |
| 18 | purge before the Ok check | not caught at first; added "a failed DELETE purges nothing" (planted cache file, DELETE of an unknown id) |

Gaps found by the check (15 `*`, 16a, 18) were closed by new checks and re-verified under the mutants.
M10 made the run hit the 240 s timeout; the eager waits now fail fast.

## Progress Log

- **2026-12-04**: `image_probe`, `image_make` and `server_transcode_test` written from the spec and the developer's
  summary; first run 18 failures, all test-side (HEAD of originals answers `Content-Length: 0`; `irot=3` is a 90°
  rotation, so the HEIC is upright 3024x4032; PNG with eXIf orientation 6 is upright 800x1200; NEF thumbs may differ
  by up to about 1.5 % in aspect; busy/drain timing). Drain updated to the team-lead ruling (running job completes
  200). Mutation check M1–M18 (above). Final: 689 checks, 10 consecutive clean runs, about 41 s. After the compatibility change: 859 checks, about 42 s.

## Known Gaps

- **HEAD** answers `Content-Length: 0` for originals and derivatives alike (pre-existing Crow HEAD handling); the test
  asserts status, representation headers and an empty body only.
- A blocked Crow worker can stall other new connections (0023 §8.3); the probes retry on new connections. Not asserted
  as a requirement.
- Range above the 8 MiB cap on a derivative is not covered (no large output without a large fixture); covered for
  originals by `server_content_test`.
- ENOSPC/write-fault injection and kill-during-publish (TC-E07, E08) are not in this script (unit tests cover the cache
  seams); no live fault journey yet. Same for eviction/delete during an open transfer and TC-E05 offline-delete races.
- Client disconnect during generation, queue-overflow drops with lazy recovery, interactive-over-eager priority and
  warm-up (TC-E09/E10 remainder) are unit-tested only; step 10 owns warm-up.
- HEIC orientation is checked for self-consistency between presets, not against an independent ground truth (the
  fixture is a real photo); the synthetic JPEG/PNG sources have exact expectations. NEF preview-vs-LibRaw selection
  is not observable over HTTP.
- `nclx`-only wide-gamut HEIC and the `untagged_wide_gamut` counter have no live fixture.
- A request that starts after the drain begins is not exercised here (`server_drain_test` owns the late-request 503).
- Media URLs (step 9), `mediaUrls=true`, nginx/TLS (TC-E14) and the soak (TC-R02) are out of scope for step 7.
- One timed sleep remains: 3 s in the eager negative check (nothing must be enqueued), and 0.4 s before SIGTERM so the
  admission waiter is queued.

## Notes

- Contract points taken from the developer: Retry-After is 2 for every rendition 503; late requests during a drain get
  the existing drain 503; 304 for an original counts `not_modified`/`full`; `mediaUrls` is `{"enabled":false}` for now
  (the test only requires an object).
