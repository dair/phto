# Writing the server part for the Image/Video Organizer program

## PHASE 1: core features, offline work

C++23, capable of running on modern Linux and macOS

Designed primarily for local networks with small number of users but quite large number of Images and Videos

Estimated total Image/Video library size is about 4 terabytes, possibly up to 10. Each file is about single megabytes to maybe single-number gigabytes for longer videos.

Images are stored as files on the disk, the root directory for images are provided through the application configuration file. There should be the possibility to provide multiple root directories to store the files in several copies to prevent loss of data in case of HDD malfunction.

There is the SQLite-based database along with the files located in the place specified in the application configuration file.

The application configuration file is supposed to be read on the start of the app and its changes when the app is running are not applied before the restart.

Images are identified with the sha256 of the entire file; this is being done to prevent duplicates.

before being stored, the image should be verified to be valid. For that, the specific libraries have been created, located in "validations/" directory: "validations/jpeg", "validations/png", "validations/heic", "validations/nef", "validations/mov", and "validations/aae" for, respectively JPEG, PNG, HEIC, Nikon NEF, MOV/MP4, and Apple AAE sidecar files. A common wrapping interface (IValidator) is used across all formats.

AAE files are sidecar files produced by Apple devices; they are stored using their parent image's content hash as a filename prefix, preserving the pairing relationship. Orphan AAE files (added before their parent) are relocated when the parent arrives.

The imagestore utility provides batch import from stdin with bounded concurrency, progress tracking, and an error log file.

The invalid image (i.e., image that failed to be validated with the appropriate validation library) should not be added and the appropriate request should return appropriate error.

The facade interface should provide functions to:

* Add image: accepts raw data as a parameter, returns either the id of the image (which is the sha256 hash of the source file), or error: broken image, duplicate image, not supported format, other errors possibly.
* Get image by id; all of the image's tags should be provided along with the image, maybe in a separate return or something
* Get list of IDs of images by given set of tags: all images should be associated with all tags provided; Pagination should be supported, i.e., the index of the starting image and number of images to return

Offer more interface functions.

## PHASE 2: network features, HTTP-accessible daemon

The program created at PHASE 1 becomes web-ready.

Network protocol is HTTP(S), Crow is the library for handling HTTP(S) requests

Secure authentication on the web today is Bearer token authentication using JWT (JSON Web Tokens), typically passed in the Authorization: Bearer <token> header. It's the backbone of most modern REST APIs and OAuth 2.0 flows. The application will use jwt-cpp library to handle the authentication.

## Plan status overview (updated 2026-12-04)

Each plan carries its own `Status` line; this table is a summary. Per-plan design documents are indexed in the project `CLAUDE.md`.

| Plan | Status |
|---|---|
| 0001–0004 | Implemented |
| 0005 MONITORING | Substantially implemented (`imagerd` exports metrics via admin `GET /stats` and Prometheus `GET /metrics`; no OpenTelemetry) |
| 0006 UTILITY | Implemented (`--graph` later removed by 0016; `--delete`, `--memory-report` added) |
| 0007–0010 (HEIC, NEF, MOV, AAE) | Implemented |
| 0011 ARCHIVES | Planned, not implemented |
| 0012 CODING_STANDARDS | Implemented (`-Werror` via `IMAGER_WERROR`, database and validator header split; see its status table) |
| 0013 PROGRESS | Implemented |
| 0014 DISPLAY | Partially superseded (`--graph` removed by 0016) |
| 0015 GAPS | Historical snapshot, not maintained |
| 0016 VERBOSE_OUTPUT, 0017 LARGE_FILES | Implemented |
| 0018 MEMORY | Implemented; investigation closed (PNG validator failure-path leak found and fixed) |
| 0019 DELETE, 0020 TIMESTAMPS | Implemented |
| 0021 REORGANIZATION | Implemented (settings hygiene done 2026-10-31) |
| 0022 SERVER (Phase 2) | Implemented (incl. JSON access log, request ids); see [API](../user/API.md), [DEPLOYMENT](../user/DEPLOYMENT.md) |
| [0023 TRANSCODING](0023.TRANSCODING.md) | Implemented (images-first v1, steps 1–11, 2026-12-04): JPEG/PNG renditions of JPEG/PNG/HEIC/NEF, cache, admission, eager thumbnails, signed media URLs, admin warm-up, soak; video stage deferred (§13). Tests: [transcoding.md](../testing/transcoding.md) |
| [0024 E2E_TESTING](0024.E2E_TESTING.md) | Local Linux suite implemented; see [coverage and limits](../testing/e2e.md) |
| [0025 E2E_REMAINING](0025.E2E_REMAINING.md) | Local follow-up coverage implemented; [28-scenario results and limits](../testing/e2e-followup.md) |
| [0026 E2E_RECOVERY_AND_GAPS](0026.E2E_RECOVERY_AND_GAPS.md) | Local additions validated, including hour soak; [27-family results and remaining limits](../testing/e2e-next.md) |
| [0027 TRANSCODING_TESTING](0027.TRANSCODING_TESTING.md) | Largely delivered by 0023 steps 1–11; open and partial TC items listed in [transcoding.md](../testing/transcoding.md#mapping-to-plan-0027) |

## Next work

1. **Fix: PNG ingest validator ignores Adam7 interlacing** (found during 0023 step 11, pre-existing). Both
   `validations/png/validate_png.cpp` and `imager/PngStreamValidatorImpl.cpp` call `png_read_row` `height` times
   without `png_set_interlace_handling`, so an interlaced PNG is only partly decoded at ingest (libpng then warns
   `IDAT: Too much image data`). Damage in later Adam7 passes can therefore pass validation and only fail at
   rendition time (500, negative-cached). Fix: enable interlace handling and read every pass in both validators;
   add blob/stream equivalence cases with late-pass damage.
2. **Video renditions** ([0023 §13](0023.TRANSCODING.md)) — transcoding v1 (images) is done; enable it with `[transcode] enabled = true`. Next stages, in order of cost: video poster frames (one decoded frame through the existing resize/encode path, so `thumb`/`preview` of MOV/MP4 stop returning 415), then video transcoding with an out-of-process `ffmpeg` and an asynchronous `202` job contract, then WebP/AVIF output after a dependency decision. Open test items from [0027](0027.TRANSCODING_TESTING.md) are listed in [transcoding.md](../testing/transcoding.md#mapping-to-plan-0027).
3. **[0011 ARCHIVES](0011.ARCHIVES.md)** — needs a decision on which archive library to use before implementation (the project allows no new libraries without discussion).
4. **Measure decoder memory:** rendition decode paths are measured and the estimates calibrated (0023 step 5; [DEPLOYMENT.md "Rendition memory"](../user/DEPLOYMENT.md)). Still open: the ingest validator decoders and 4K HEVC MOV, and a real 45 MP NEF (the large-raw figures are extrapolated from a 6 MP file).
