# REST API Reference

HTTP(S) API served by `imagerd`. Source of truth: `server/*.cpp`. Design rationale: [plan 0022](../plan/0022.SERVER.md). For running the daemon see [Deployment and Operations](DEPLOYMENT.md).

All request and response bodies are JSON (`Content-Type: application/json`) except `PUT /items` (raw file bytes) and `GET /items/{id}/content` (raw file bytes). Field names are camelCase.

## Contents

- [Conventions](#conventions)
- [Authentication flow](#authentication-flow)
- [Error envelope and codes](#error-envelope-and-codes)
- [Pagination](#pagination)
- [Validation rules](#validation-rules)
- [Common response headers](#common-response-headers)
- [Signed media URLs](#signed-media-urls)
- Endpoints: [health](#get-health), [stats](#get-stats), [metrics](#get-metrics), [capabilities](#get-capabilities), [library warm-up](#post-derivativeswarm), [auth](#post-authlogin), [users](#get-users), [items](#put-items), [item tags](#get-itemsidtags), [global tags](#get-tags)
- [curl walkthrough](#curl-walkthrough)
- [Differences from plan 0022](#differences-from-plan-0022)

## Conventions

| Term | Meaning |
|------|---------|
| none | No authentication required |
| Bearer | `Authorization: Bearer <token>` from `POST /auth/login`; any enabled user |
| admin | Bearer, and the user's `isAdmin` is currently true |

`{id}` is an item id: 64 lowercase hex characters (SHA-256 of the file). `{login}` and `{name}` are percent-decoded path segments (`+` stays literal).

## Authentication flow

1. `POST /auth/login` with `{"login","password"}` returns a token and `expiresAt` (unix seconds).
2. Send `Authorization: Bearer <token>` on every other request (except `/health`).
3. Tokens are HS256 JWTs signed with the server secret, with the configured issuer. The lifetime is `[auth].token_ttl_seconds` (default 43200 = 12 h). There is no refresh endpoint: log in again.

**Revocation is live.** On every request the server re-reads the user from the user database after verifying the token. A deleted or disabled user gets `401` immediately even with an unexpired token. `isAdmin` and `fullName` come from the database, not the token, so promotion/demotion takes effect on the next request. Changing a password does not invalidate existing tokens.

**Login throttle** (in memory, reset on restart; the window and lockout are `[auth].lockout_seconds`, default 900 s):

| Key | Failures to lock out (default) | Config key | Reset by |
|-----|--------------------------------|------------|----------|
| login name | 5 | `[auth].max_login_failures` | a successful login for that login |
| client IP | 20 | `[auth].max_ip_failures` | never (only expiry) |

Failures counted: unknown user or wrong password. A locked-out key gets `429 TooManyRequests` with `Retry-After: <lockout_seconds>` (900 by default), even for the correct password. The check runs before credential verification. Disabled-account attempts (correct password) return `403` and do not count. The client IP is the TCP peer address, unless the peer is listed in `[server].trusted_proxies`, in which case it is taken from `X-Forwarded-For` (see [Deployment](DEPLOYMENT.md#reverse-proxy)).

Every `401` carries `WWW-Authenticate: Bearer`.

## Error envelope and codes

Every error produced by a handler or the auth/size middleware is:

```json
{"error":{"code":"NotFound","message":"item not found"}}
```

`code` is a stable string; `message` is human-readable and may change. 500 messages are always the generic `internal error`; details go to the log.

| Status | `code` | Typical cause |
|--------|--------|---------------|
| 400 | `BadRequest` | Malformed JSON, missing/ill-typed field, bad id/tag/login/query value |
| 400 | `BrokenFile` | Uploaded file failed format validation |
| 401 | `Unauthorized` | Missing/invalid/expired token, deleted or disabled user, wrong credentials |
| 403 | `Forbidden` | Admin required; account disabled (login) |
| 404 | `NotFound` | Item, tag, or user does not exist |
| 406 | `NotAcceptable` | `GET /items/{id}/content`: `Accept` admits no producible representation, or a rendition was requested while transcoding is disabled |
| 409 | `Conflict` | Duplicate user or tag; ambiguous AAE sidecar |
| 409 | `LastAdmin` | Operation would leave no enabled admin |
| 413 | `TooLarge` | JSON body over 64 KiB; upload over `max_upload_mb`; per-format size limit; rendition source over the pixel cap or memory budget |
| 415 | `UnsupportedFormat` | Upload extension/format not supported; `thumb`/`preview` of a video or AAE item |
| 429 | `TooManyRequests` | Login / password-change throttle (with `Retry-After`) |
| 500 | `Internal` | Storage, database, or config error; unexpected exception |
| 503 | `ServiceUnavailable` | Server is shutting down (draining) and the request started after the signal; sent with `Retry-After: <drain_timeout_s>` and `Connection: close`. Applies to every route including `GET /health`. Also `GET /items/{id}/content` when the rendition queue is full or the wait expired (`Retry-After: 2`) |

Facade `ErrorCode` mapping (`server/Json.cpp:19`): `BrokenFile`->400/`BrokenFile`, `DuplicateFile`->409/`Conflict`, `UnsupportedFormat`->415, `FileNotFound`->404/`NotFound`, `StorageError`/`DatabaseError`/`ConfigError`->500/`Internal`, `AmbiguousSidecar`->409/`Conflict`, `TooLarge`->413.

Responses that do not use the envelope: `204 No Content`, `206`, `304`, `416` (empty bodies), and routing-level responses for unknown paths or methods (Crow's default 404/405; not guaranteed to carry an envelope).

## Pagination

Listing routes (`GET /items`, `GET /tags`, `GET /users`) accept:

| Param | Type | Range | Default |
|-------|------|-------|---------|
| `offset` | integer | 0..2147483647 | 0 |
| `limit` | integer | 1..500 | 50 |

Out-of-range or non-numeric values return `400 BadRequest` (no clamping). Only `GET /items` echoes `offset` and `limit` in the response; the others return just the array. There is no total count: fetch until a page returns fewer than `limit` entries.

## Validation rules

| Item | Rule |
|------|------|
| Item id | exactly 64 chars `[0-9a-f]` (uppercase rejected) |
| Tag name | 1..255 bytes, valid UTF-8, no comma, no control characters (bytes < 0x20, 0x7F, NUL) |
| User login (create) | 1..64 chars from `[A-Za-z0-9._@-]` |
| Login request | `login` <= 64 bytes, `password` <= 1024 bytes (no charset check, to avoid enumeration) |
| fullName | 1..255 bytes |
| Password (set/create/change) | 8..1024 bytes |
| JSON body | <= 64 KiB (65536 bytes) on every route except `PUT /items`; larger gives `413 TooLarge` before the body is read (when `Content-Length` is declared) |
| Upload body | non-empty and <= `[server].max_upload_mb` (default 4096 MiB); also per-format limits from `[file_size_limits]` |
| Upload filename | at most 255 bytes after stripping directories (`/` and `\`), no control characters, not `.` or `..` |

## Common response headers

Added to every response by the middleware (`server/AuthMiddleware.h:60`):

- `X-Content-Type-Options: nosniff`
- `Cache-Control: no-store`, unless the handler set one (only successful item content does)
- `X-Request-Id`: the request's id. A client-supplied `X-Request-Id` matching `^[A-Za-z0-9._-]{1,64}$` is echoed; otherwise the server generates a 32-character hex id. Also present on early rejects (`413`, `401` on `PUT /items`). For paths that match no route (`404` from Crow), a client-supplied value is ignored and a generated id is always returned. The id is recorded in the [JSON access log](DEPLOYMENT.md#request-ids).

## Endpoints

### GET /health

Auth: none. Liveness probe.

`200` `{"status":"ok"}`

`503` (error envelope, code `ServiceUnavailable`) while the server is draining for shutdown, so load balancers stop routing to it. See [Running imagerd](DEPLOYMENT.md#running-imagerd).

### GET /stats

Auth: Bearer. The response grows for admins.

`200` for a non-admin user:

```json
{"imageCount":1234,"tagCount":17}
```

For an admin, the same two fields plus a `server`, a `library` and a `transcode` section (all values below are illustrative; field names and structure come from `server/ServerMetrics.cpp`):

```json
{
  "imageCount": 1234,
  "tagCount": 17,
  "server": {
    "uptime_seconds": 86400,
    "in_flight_requests": 1,
    "upload_bytes_total": 52428800,
    "rejected_total": {"too_large": 0, "unauthorized": 3, "throttled": 0},
    "logins_total": {"success": 12, "failure": 3},
    "media_url_auth_total": {"ok": 40, "expired": 1, "invalid": 0, "disabled_user": 0},
    "process": {"resident_memory_bytes": 98304000, "peak_resident_memory_bytes": 167772160},
    "requests": [
      {"method": "GET", "route": "/items", "status_class": "2xx", "count": 40},
      {"method": "POST", "route": "/auth/login", "status_class": "4xx", "count": 3}
    ],
    "request_duration": [
      {"route": "/items", "count": 40, "sum_seconds": 0.12,
       "buckets": [{"le": 0.0001, "count": 0}, "...", {"le": "+Inf", "count": 40}]}
    ]
  },
  "library": {
    "counters": {"images_added": 20, "images_failed": 1},
    "gauges": {"pool_queue_depth": 0},
    "histograms": {
      "validate": {"count": 21, "sum_seconds": 0.8,
                   "buckets": [{"le": 0.0001, "count": 0}, "...", {"le": "+Inf", "count": 21}]}
    }
  }
}
```

- `server.requests` lists only non-zero (method, route, status class) combinations. `server.request_duration` lists only routes with at least one sample.
- `route` is a fixed template (`/items/{id}`, `/tags/{name}`, ...), never the concrete path; anything not matching a registered route is `other`. `method` is one of `GET PUT POST DELETE PATCH HEAD OPTIONS other`; `status_class` is `2xx`, `3xx`, `4xx` or `5xx`.
- `rejected_total` counts every `401`, `413` and `429` response. `logins_total` counts `POST /auth/login` answered `200` (success) or `401`/`403` (failure). `upload_bytes_total` counts bytes accepted into the upload spool, including uploads later rejected by validation. `media_url_auth_total` counts [signed media URL](#signed-media-urls) attempts (a content `GET`/`HEAD` without `Authorization` that carries at least one of `u`, `exp`, `sig`) by outcome: `ok`; `expired` (authentic signature outside its validity window); `invalid` (missing/repeated/malformed parameter, bad signature including after a password change or user recreation, or media URLs disabled); `disabled_user` (user deleted or disabled). Failed attempts also count in `rejected_total.unauthorized`.
- Histogram `buckets` are cumulative, `le` is in seconds, and the last bucket is `"+Inf"`. Early `413` rejections are counted in `requests` but not in `request_duration` or `in_flight_requests`.
- `library` mirrors `Imager::metrics()` with its snake_case names (`images_added`, `validate`, `hash`, ...); see [Metrics and Monitoring](metrics.md) for the list. Library histograms use the same bucket layout (100 ns to 30 s, then `+Inf`).
- `transcode` is `{"enabled":false}` when `[transcode]` is disabled. When enabled it holds `enabled: true`, `requests` (`thumb`/`preview`/`full` x `original`, `hit`, `miss`, `not_modified`, `busy`, `too_large`, `failed`, `unsupported`), `jobs_run`, the gauges `running`, `waiting`, `reserved_bytes`, `cache_bytes`, `cache_files`, `negative_entries`, the counters `evictions`, `write_failures`, `untagged_wide_gamut`, `eager_queued`, `eager_dropped`, the per-origin worker outcomes `eager_generated`/`eager_failed`/`eager_skipped` (upload-triggered thumbnails) and `warm_queued`/`warm_generated`/`warm_failed`/`warm_skipped`/`warm_dropped` (library warm-up), `warm` (the [warm-up status body](#post-derivativeswarm); `{"state":"disabled"}` when `[transcode]` is disabled, in which case `transcode` is `{"enabled":false,"warm":{"state":"disabled"}}`), and `duration` (a histogram per `source` x `size` that has samples, same bucket layout as `request_duration`). See [Metrics](metrics.md#rendition-metrics-imagerd).
- Nothing user-identifying is recorded (no logins, item ids, IPs or concrete paths).

Errors: `401 Unauthorized`, `500 Internal`.

### GET /metrics

Auth: admin. The same data as the admin `/stats` sections, in Prometheus text exposition format 0.0.4, for scraping. A missing or invalid token gets `401`; a valid non-admin token gets `403 Forbidden`.

`200`, `Content-Type: text/plain; version=0.0.4; charset=utf-8`. Excerpt (names and layout from `server/ServerMetrics.cpp`; values illustrative):

```text
# HELP phto_http_requests_total HTTP responses by method, route template and status class.
# TYPE phto_http_requests_total counter
phto_http_requests_total{method="GET",route="/items",status_class="2xx"} 40
phto_http_requests_total{method="POST",route="/auth/login",status_class="4xx"} 3
# HELP phto_http_request_duration_seconds Request handling time by route template.
# TYPE phto_http_request_duration_seconds histogram
phto_http_request_duration_seconds_bucket{route="/items",le="+Inf"} 40
phto_http_request_duration_seconds_sum{route="/items"} 0.12
phto_http_request_duration_seconds_count{route="/items"} 40
# TYPE phto_http_requests_in_flight gauge
phto_http_requests_in_flight 1
phto_http_rejected_total{reason="unauthorized"} 3
phto_logins_total{result="failure"} 3
phto_uptime_seconds 86400
```

Metric families:

| Family | Type | Labels |
|--------|------|--------|
| `phto_http_requests_total` | counter | `method`, `route`, `status_class` |
| `phto_http_request_duration_seconds` | histogram | `route`, `le` |
| `phto_http_requests_in_flight` | gauge | |
| `phto_http_rejected_total` | counter | `reason` = `too_large`, `unauthorized`, `throttled` |
| `phto_upload_bytes_total` | counter | |
| `phto_logins_total` | counter | `result` = `success`, `failure` |
| `phto_media_url_auth_total` | counter | `result` = `ok`, `expired`, `invalid`, `disabled_user` |
| `phto_uptime_seconds` | gauge | |
| `phto_process_resident_memory_bytes` | gauge | (VmRSS from `/proc/self/status`; 0 where unavailable) |
| `phto_process_resident_memory_peak_bytes` | gauge | (VmHWM) |
| `phto_rendition_requests_total` | counter | `size` = `thumb`, `preview`, `full`; `result` = `original`, `hit`, `miss`, `not_modified`, `busy`, `too_large`, `failed`, `unsupported` |
| `phto_transcode_duration_seconds` | histogram | `source` = `jpeg`, `png`, `heic`, `nef`; `size`; `le` (generated renditions only) |
| `phto_transcode_running`, `phto_transcode_waiting`, `phto_transcode_reserved_bytes` | gauge | rendition jobs running / waiting for admission / memory reserved |
| `phto_derivative_cache_bytes`, `phto_derivative_cache_files` | gauge | derivative cache size |
| `phto_derivative_evictions_total`, `phto_derivative_write_failures_total`, `phto_transcode_untagged_wide_gamut_total`, `phto_transcode_jobs_total`, `phto_transcode_eager_queued_total`, `phto_transcode_eager_dropped_total` | counter | |
| `phto_library_<name>_total` | counter | one per library counter |
| `phto_library_<name>` | gauge | one per library gauge |
| `phto_library_<name>_seconds` | histogram | one per library histogram |

Label semantics match the [`/stats` notes](#get-stats). For a scrape configuration see [Deployment: Monitoring](DEPLOYMENT.md#monitoring).

Errors: `401 Unauthorized`, `403 Forbidden`, `500 Internal`.

### POST /auth/login

Auth: none. Body (<= 64 KiB):

```json
{"login":"alice","password":"correct horse"}
```

`200`:

```json
{"token":"<jwt>","expiresAt":1793000000,"login":"alice","fullName":"Alice","isAdmin":false}
```

| Status | `code` | When |
|--------|--------|------|
| 400 | `BadRequest` | body not an object with string `login` and `password`; login > 64 bytes or password > 1024 bytes |
| 401 | `Unauthorized` | unknown user or wrong password (identical response) |
| 403 | `Forbidden` | correct credentials, account disabled |
| 429 | `TooManyRequests` | throttled; header `Retry-After: 900` |

### GET /auth/me

Auth: Bearer. `200` `{"login","fullName","isAdmin"}`. Errors: `401`.

### POST /auth/password

Auth: Bearer. Changes the caller's own password.

Body: `{"oldPassword":"...","newPassword":"..."}` (new: 8..1024 bytes). `204` on success.

Errors: `400 BadRequest` (shape, new password length, `oldPassword` over 1024 bytes), `401 Unauthorized` (not authenticated, or `oldPassword` wrong), `429 TooManyRequests` with `Retry-After: 900` (see below).

A wrong `oldPassword` counts as a failure against the **same** per-login and per-IP counters as `POST /auth/login` (shared budget: guesses through either endpoint add up). A locked-out key gets `429` before the password is checked, even with the correct `oldPassword`. A successful change resets the per-login counter.

### GET /users

Auth: admin. Query: `offset`, `limit` ([Pagination](#pagination)). `200`:

```json
{"users":[{"login":"alice","fullName":"Alice","isAdmin":true,"enabled":true,"createdAt":1793000000,"updatedAt":1793000000}]}
```

`createdAt`/`updatedAt` are unix seconds. Errors: `400`, `401`, `403`. Password material is never returned.

### POST /users

Auth: admin. Body requires all four fields: `login` (string), `fullName` (string), `password` (string), `isAdmin` (boolean). New users are enabled.

`201` with the user object (as in `GET /users`).

Errors: `400 BadRequest` (missing/ill-typed field, login charset/length, fullName, password), `401`, `403`, `409 Conflict` (login exists).

### GET /users/{login}

Auth: admin. `200` user object. Errors: `400` (bad percent-encoding), `401`, `403`, `404 NotFound`.

### PATCH /users/{login}

Auth: admin. Body: JSON object with at least one of `fullName` (string), `password` (string), `isAdmin` (bool), `enabled` (bool). Unknown fields, wrong types, or an empty object return `400`.

`204` on success. Errors: `400`, `401`, `403`, `404 NotFound`, `409 LastAdmin` (demoting or disabling the last enabled admin).

### DELETE /users/{login}

Auth: admin. `204`. Admins may delete themselves unless they are the last enabled admin. Errors: `400`, `401`, `403`, `404 NotFound`, `409 LastAdmin`.

### PUT /items

Auth: Bearer (any user). Uploads one file. The body is the raw file bytes (any `Content-Type`).

Filename: header `X-Filename`, else query `?filename=`. Only the extension and base name matter: the extension selects the validator. The server hashes the content; the id is the SHA-256.

| Status | Body | When |
|--------|------|------|
| 201 | `{"id":"<64 hex>","duplicate":false}` | stored |
| 200 | `{"id":"<64 hex>","duplicate":true}` | identical content already stored (not an error) |

Errors:

| Status | `code` | When |
|--------|--------|------|
| 400 | `BadRequest` | no filename, bad filename, empty body |
| 400 | `BrokenFile` | content fails validation |
| 401 | `Unauthorized` | |
| 409 | `Conflict` | ambiguous AAE sidecar |
| 413 | `TooLarge` | over `max_upload_mb` or the per-format limit (see below) |
| 415 | `UnsupportedFormat` | |
| 500 | `Internal` | spool or storage/database failure |

**Size limit and connection close.** The limit is checked when the request headers arrive. If `Content-Length` is above `max_upload_mb`, the server answers `413 TooLarge` without reading the body, sends `Connection: close`, drains at most 1 MiB of what the client is still sending, and closes the connection. A request with `Expect: 100-continue` gets the 413 instead of `100 Continue`. A chunked body, or one without `Content-Length`, is cut off with `413` as soon as the bytes received pass the limit. The same applies to every other route with the 64 KiB JSON limit. An unauthenticated `PUT /items` with a declared length above 64 KiB gets `401`, not `413`. Clients should be ready for the connection to close after a 413 and retry on a new one.
Supported formats: [formats.md](formats.md). Memory behaviour for large uploads: [Deployment](DEPLOYMENT.md#large-uploads-and-memory).

### GET /items

Auth: Bearer. Lists items in database order (no sort parameter).

| Query | Type | Meaning |
|-------|------|---------|
| `tags` | string | Comma-separated tag names; item must have all (AND). May be repeated; duplicates ignored. Each name follows the tag rule; empty elements give 400. |
| `untagged` | `true`/`false` | Only items with no tags. Cannot be combined with `tags` (400). |
| `offset`, `limit` | integer | [Pagination](#pagination) |
| `mediaUrls` | `true`/`false` | `true` adds a `contentUrl` to every item (see [Signed media URLs](#signed-media-urls)). Any other value, or a repeated `mediaUrls`, gives 400. |

Tag names containing commas cannot be filtered with this parameter. A `%00` anywhere in the query returns 400.

`200`:

```json
{"items":[{"id":"<64 hex>","name":"IMG_0001.jpg","size":2481920,"ext":"jpg","tags":["holiday","2026"]}],"offset":0,"limit":50}
```

With `mediaUrls=true` each item also carries `"contentUrl":"/items/<id>/content?u=alice&exp=1796400000&sig=<22 chars>"`. No `contentUrl` is returned when media URLs are disabled (`media_url_ttl_s = 0`).

Errors: `400 BadRequest`, `401`, `500 Internal`.

### GET /items/{id}

Auth: Bearer. `200` single item object as above. Query: `mediaUrls=true|false` as for [GET /items](#get-items) (adds `contentUrl`). Errors: `400` (id format, bad `mediaUrls`), `401`, `404 NotFound`, `500`.

### GET /items/{id}/content

Auth: Bearer, or a [signed media URL](#signed-media-urls) (`u`, `exp`, `sig`) when the request has no `Authorization` header. Returns the stored file or, when asked (or when the client cannot display the stored format), a **rendition**: a resized, re-encoded JPEG or PNG ([plan 0023](../plan/0023.TRANSCODING.md)). `HEAD` takes the same path as `GET` (and may therefore generate a rendition).

Query parameters (exact lowercase tokens; anything else, including an empty value, is `400`):

| Parameter | Values | Default |
|-----------|--------|---------|
| `size` | `thumb` (long edge 512 px), `preview` (2048 px), `full` (source size, never upscaled) | `full` |
| `format` | `auto`, `jpeg`, `png`, `original` | `auto` |

**Backward compatible:** a request with neither `size` nor `format` returns the original bytes of every item, exactly as before renditions existed, whether or not transcoding is enabled; `Accept` is not consulted and there is no `Vary`. Negotiation applies as soon as either parameter is present, so browsers and apps that want a displayable image should pass `?size=` (or `?format=auto`); `?size=full` alone consults `Accept` for the format.

`format=original` requires `size=full` (else `400`). Precedence: `?format` > `Accept` > server default. `Accept` is consulted only for an image with `format=auto`; an absent or unusable `Accept` means `*/*`, and wildcards admit only `image/jpeg` and `image/png` (never HEIC or NEF).

The table applies when at least one of the two parameters is present (for `size=full` with `format=auto`, i.e. `?size=full` or `?format=auto`):

| Source | `size=full`, `format=auto` | `thumb` / `preview` |
|--------|----------------------------|---------------------|
| JPEG, PNG | the original | JPEG derivative of a JPEG, PNG of a PNG |
| HEIC/HEIF | the original if `Accept` lists `image/heic` (or `image/heif`) explicitly, else a JPEG derivative | JPEG |
| NEF | JPEG derivative (the raw file is served only with `format=original`) | JPEG |
| MOV, MP4, AAE | the original | `415` |

`format=jpeg|png` gives the original if `size=full` and the stored file already has that format, otherwise a derivative. A derivative is switched to the other of JPEG/PNG by `?format=` or `Accept` (alpha is composited on white for JPEG).

Request headers:

| Header | Behaviour |
|--------|-----------|
| `Range: bytes=a-b`, `bytes=a-`, `bytes=-n` | Single range only, for originals and renditions alike. Malformed or multi-range headers are ignored and the full body is returned with 200. |
| `If-None-Match` | Matches the response's `ETag` (weak `W/` prefix tolerated), lists, or `*`; gives 304. For a rendition it is evaluated before generation, so a revalidation never decodes. |
| `Accept` | See above. |

| Status | Meaning | Headers |
|--------|---------|---------|
| 200 | Full body (file streamed) | `Content-Type`, `Accept-Ranges: bytes`, `ETag`, `Cache-Control: private, max-age=31536000, immutable`, `Vary: Accept` when `Accept` was consulted |
| 206 | Partial content | as 200 plus `Content-Range: bytes first-last/size` |
| 304 | `If-None-Match` matched | `ETag`, `Cache-Control`, `Vary` as for 200 |
| 416 | Range start beyond end of file, or zero-length suffix | `Content-Range: bytes */size`, `Accept-Ranges: bytes` |

- `ETag` of an original is `"<id>"`; of a rendition `"<id>.<size>.<jpg|png>.r1"` (`r1` is the pipeline revision, also reported by [`/capabilities`](#get-capabilities)). A derivative never goes stale: the id is the SHA-256 of the source bytes.
- `Cache-Control` changed from `private, immutable` to `private, max-age=31536000, immutable`, so browsers no longer revalidate on every view. A deleted item can stay visible from the same user's private cache.
- `Vary: Accept` is sent exactly when `Accept` was consulted (an image with `format=auto`), including on `406`. Videos, AAE, explicit `format` and `400` responses carry no `Vary`.
- Each 206 is capped at 8 MiB (8388608 bytes): a longer request is truncated and `Content-Range` reports the bytes actually sent, so clients must continue from `last+1`. The conditional check precedes the file-size check.
- **Metadata:** renditions contain no EXIF (GPS, serial numbers, maker notes), XMP, IPTC or comments; orientation is baked into the pixels and an ICC profile is kept. **Originals are byte-identical to what was uploaded**, including GPS, for any authenticated user.
- Renditions are generated on first request and cached on disk; later requests are served from the cache. Plain-HTTP clients should lazy-load thumbnails and retry an image that fails with `503`.

`Content-Type` of originals by extension: jpg/jpeg `image/jpeg`, png `image/png`, heic/heif `image/heic`, nef `image/x-nikon-nef`, mov `video/quicktime`, mp4 `video/mp4`, aae `application/xml`, otherwise `application/octet-stream`. Renditions are `image/jpeg` or `image/png`.

Errors (envelope):

| Status | `code` | When |
|--------|--------|------|
| 400 | `BadRequest` | Bad id, bad `size`/`format`, or `format=original` with `size` other than `full` |
| 401 | `Unauthorized` | |
| 404 | `NotFound` | Unknown item, or file missing on disk |
| 406 | `NotAcceptable` | `Accept` admits neither JPEG nor PNG, or a rendition is needed but `[transcode]` is disabled |
| 413 | `TooLarge` | Source over `max_source_megapixels` or the memory budget |
| 415 | `UnsupportedFormat` | `thumb`/`preview` of a video or AAE item |
| 500 | `Internal` | Decode or encode failure (logged; remembered for 10 minutes) |
| 503 | `ServiceUnavailable` | Rendition queue full, wait expired, or the server is shutting down; `Retry-After: 2` |

**503 handling:** retry after `Retry-After` seconds (2), preferably with a small backoff and jitter. A `503` means "capacity, not failure": the work was not started or was cancelled. Eager thumbnails after upload make it rare for grids.

Errors from negotiation and generation use the JSON envelope; `Vary: Accept` is added to them when `Accept` was consulted.

### Signed media URLs

`<img>`, `srcset`, `<video>` and AVPlayer cannot send an `Authorization` header. A Bearer client can instead ask for **signed media URLs** and hand those to the browser.

**Flow.**

1. `GET /items?mediaUrls=true` (or `GET /items/{id}?mediaUrls=true`) with the Bearer token. Each item gets `contentUrl`, a path relative to the server origin:
   `/items/<id>/content?u=<login, percent-encoded>&exp=<unix seconds>&sig=<22 characters base64url>`
2. Use it as an image source, appending rendition parameters (they are **not** signed, so one URL serves every size and format):
   ```html
   <img src="https://imager.example.lan/items/ab12…/content?u=alice&exp=1796400000&sig=Zk3…&size=thumb"
        srcset="https://imager.example.lan/items/ab12…/content?u=alice&exp=1796400000&sig=Zk3…&size=thumb 512w,
                https://imager.example.lan/items/ab12…/content?u=alice&exp=1796400000&sig=Zk3…&size=preview 2048w"
        sizes="(max-width: 600px) 100vw, 512px">
   ```
   ```
   curl -o thumb.jpg 'https://imager.example.lan/items/<id>/content?u=alice&exp=1796400000&sig=<sig>&size=thumb'
   ```
   Always take the whole `contentUrl` from the server and add `&size=…&format=…`; do not rebuild it.

**What a URL grants.** Read access to the *content* of that one item as that one user: `GET` and `HEAD` of `/items/<id>/content`, with `Range`, `If-None-Match` and every `size`/`format`. It is not accepted on any other route or method (such a request is an ordinary unauthenticated request: `401`), cannot mint further URLs, and cannot list, upload, delete or read statistics. Changing the item id, the login, `exp` or `sig` invalidates it.

**Lifetime.** With `ttl = [auth].media_url_ttl_s` (default 86400, `0` disables) and `bucket = min(21600, ttl / 4)` (at least 1 s), `exp = floor(now / bucket) * bucket + ttl`. A URL is therefore identical for the length of one bucket (browser caches keep hitting the same URL) and stays valid for more than `ttl - bucket` seconds (at least 18 h with the defaults). A URL is valid iff `now < exp` and `exp <= now + ttl + bucket` (a far-future `exp` is rejected even if it is signed, e.g. after `ttl` was lowered), and the signature, user and credentials below check out. Refresh the URLs (re-list) at least once per `ttl - bucket`; a new bucket gives new URLs, so cached images are refetched once per bucket.

**Revocation.** The signature key is derived from the JWT secret and the signature also covers the user's creation time and a digest of the stored password record. A URL stops working when:

- it expires;
- the user is deleted (also if recreated with the same login: the new account has a new creation time), or disabled (it works again if the user is re-enabled before `exp`);
- the user's **password is changed** (this differs from Bearer tokens, which survive a password change);
- the JWT secret is rotated (all URLs and all tokens);
- `media_url_ttl_s` is set to `0` and the server restarted.

Demoting or promoting a user does not matter: the content route does not depend on `isAdmin`.

**Precedence and strictness.**

- A request with *any* `Authorization` header is judged by that header alone: the media parameters are ignored and there is no fallback, even if the signature is valid and the Bearer token is not.
- `u`, `exp` and `sig` must each appear exactly once; `exp` must be plain decimal digits without a leading zero; a `%00` anywhere in the query is rejected. Anything else is `401`.
- Every failure is `401 Unauthorized` with `WWW-Authenticate: Bearer` and the usual envelope; the response does not say which check failed.
- Responses to media-URL requests carry `Referrer-Policy: no-referrer`.

**Security notes.** A media URL is a capability: anyone who obtains it can read that item until it expires. It is visible in the browser history and in the logs of any proxy that records query strings. `imagerd`'s own access log never contains the query string; configure your reverse proxy the same way ([Deployment: Reverse proxy](DEPLOYMENT.md#reverse-proxy)). Use TLS where URLs can cross untrusted networks. Monitor `phto_media_url_auth_total` ([metrics](metrics.md#media-url-metrics-imagerd)).

### GET /capabilities

Auth: Bearer (any user). Describes the renditions the server offers:

```json
{"image":{"formats":["image/jpeg","image/png"],"sizes":{"thumb":512,"preview":2048},"revision":"r1","enabled":true},
 "video":{"transcode":false},"mediaUrls":{"enabled":true,"ttlSeconds":86400}}
```

`image.enabled` is `false` when `[transcode]` is disabled: originals are still served, but `thumb`/`preview` and format conversion answer `406`. `mediaUrls.enabled` is `false` (and `ttlSeconds` `0`) when `[auth].media_url_ttl_s = 0`: no `contentUrl` is minted and media URLs are not accepted; otherwise `ttlSeconds` is that setting. See [Signed media URLs](#signed-media-urls).

Errors: `401 Unauthorized`.

### POST /derivatives/warm

Auth: Bearer, **admin only** (`401` without a token, `403` for a non-admin). Starts a **library warm-up**: a server-side background run that generates the `thumb` (or `preview`) rendition of every image already in the library, so the first view of each image is a cache hit. Use it once after enabling `[transcode]` on an existing library (or after bulk `imagestore` imports, which do not trigger eager thumbnails). See [Deployment: Warming an existing library](DEPLOYMENT.md#warming-an-existing-library).

Query: `size=thumb|preview` (default `thumb`). `full` is rejected on purpose (it is expensive and a `full` derivative is only useful on demand), as is any other value, a repeated `size` or an encoded NUL: `400 BadRequest`.

- `202 Accepted` with the [status body](#warm-up-status-body) (`"state":"running"`). The run continues after the response.
- `409 Conflict` if a warm-up is already running: the body is the current status body plus the usual error envelope (`"error":{"code":"Conflict","message":"a warm-up is already running"}`). The request is not idempotent and never restarts or changes the running one; cancel it first to start another size.
- `409 Conflict` with the plain error envelope and message `transcoding is disabled` when `[transcode]` is disabled.

How it works: one thread pages through the library (200 items per page) and, for each image, queues the rendition that default negotiation would choose for that size (PNG for PNG sources, JPEG for everything else) into the eager worker's queue. The submitter **blocks** while the queue is half full (it never drops jobs, and the other half stays free for upload thumbnails). The worker is the same single background worker as for uploads and takes a job only when no request is waiting for a rendition slot, so **interactive requests always have priority** and a warm-up slows down only when the server is idle enough. Videos and AAE sidecars, and renditions that are already cached or remembered as failed, are skipped. The run is `done` when every queued job has completed.

The state is kept in memory only: after a restart it is `idle`. Items added or deleted while the run pages through the library may be seen or missed (offset paging); a missed new image still gets its eager thumbnail from the upload, and everything else generates lazily on first view.

### GET /derivatives/warm

Auth: Bearer, admin only. `200` with the status body of the current or last run (`{"state":"idle",...}` before any run since start). Works when transcoding is disabled: `{"state":"disabled"}`.

### DELETE /derivatives/warm

Auth: Bearer, admin only. Cancels a running warm-up: listing and submitting stop, queued warm jobs are dropped (upload thumbnails stay queued) and the job that is already running finishes. The call returns when the run has ended (at most one rendition, bounded by `job_timeout_ms`) with `200` and the status body, whose `state` is `cancelled`. When nothing is running it is a no-op: `200` with the unchanged status (idempotent). A drain (SIGTERM) cancels a running warm-up in the same way.

#### Warm-up status body

```json
{"state":"running","size":"thumb","scanned":4200,"queued":3100,"generated":2950,"skipped":1090,"failed":3,
 "startedAt":1764800000,"finishedAt":null}
```

- `state`: `idle` (never run since start), `running`, `done`, `cancelled`, `failed` (the library listing itself failed, e.g. a database error; individual rendition failures only count in `failed`), or `disabled` (then it is the only field).
- `size`: `thumb` or `preview`. `scanned`: items listed. `queued`: image items submitted to the worker. `skipped`: items already cached or negative-cached, and non-images (video, AAE). `generated` and `failed`: outcomes of this run's jobs, counted when the worker finishes them. `startedAt`/`finishedAt`: epoch seconds, `null` until set.
- `done` means listing ended and every queued job has completed; while `running`, `queued` minus the jobs already counted in `generated`, `failed` and the worker-side part of `skipped` is the work still in flight.
- The same body is `transcode.warm` of the admin [`GET /stats`](#get-stats); Prometheus has `phto_transcode_warm_running`, `phto_transcode_warm_generated_total` and `phto_transcode_warm_failed_total` ([metrics](metrics.md#rendition-metrics-imagerd)).

Errors (all three): `401 Unauthorized`, `403 Forbidden`.

### DELETE /items/{id}

Auth: Bearer (any user, not admin-only). Deletes the item from all targets and cascades to its AAE sidecars (all of them). Deleting an AAE item directly removes only that AAE. `204`. Errors: `400`, `401`, `404 NotFound`, `500`.

### GET /items/{id}/tags

Auth: Bearer. `200` `{"tags":["a","b"]}`. Errors: `400`, `401`, `404 NotFound` (item).

### PUT /items/{id}/tags

Auth: Bearer. Replaces the item's tag set. Body: `{"tags":["a","b"]}` (empty array clears). Unknown tags are created. `200` `{"tags":[...]}` with the resulting set.

Errors: `400 BadRequest` (shape or tag name), `401`, `404 NotFound` (item), `500`.

### POST /items/{id}/tags

Auth: Bearer. Adds tags to the existing set. Body: `{"tags":["a","b"]}` or `{"tag":"a"}`. Already-present tags are ignored. `200` `{"tags":[...]}` with the resulting set. Errors as PUT.

### DELETE /items/{id}/tags/{tag}

Auth: Bearer. Removes one tag from an item. `{tag}` is percent-encoded. `204`.

Errors: `400` (id, percent-encoding, tag name), `401`, `404 NotFound` (item missing, or tag not set on item; message distinguishes), `500`.

### GET /tags

Auth: Bearer. Query: `offset`, `limit`. `200` `{"tags":["a","b"]}`. Errors: `400`, `401`, `500`.

### POST /tags

Auth: Bearer (any user). Body `{"name":"holiday"}`. `201` `{"name":"holiday"}`. Errors: `400` (shape or name), `401`, `409 Conflict` (exists), `500`.

### DELETE /tags/{name}

Auth: Bearer (any user). Deletes the tag globally and unbinds it from all items. `204`. Errors: `400`, `401`, `404 NotFound`, `500`.

## curl walkthrough

Assumes `imagerd` on `http://127.0.0.1:8443` and an admin `alice` created with `imageradmin` ([Deployment](DEPLOYMENT.md#first-admin-bootstrap)). Use `-k` or `--cacert` with a self-signed TLS certificate.

```bash
BASE=http://127.0.0.1:8443

# Log in; extract the token (jq optional)
TOKEN=$(curl -s -X POST $BASE/auth/login \
  -H 'Content-Type: application/json' \
  -d '{"login":"alice","password":"s3cret-pass"}' | jq -r .token)
AUTH="Authorization: Bearer $TOKEN"

# Upload; X-Filename selects the validator by extension
curl -s -X PUT $BASE/items -H "$AUTH" -H 'X-Filename: IMG_0001.jpg' --data-binary @IMG_0001.jpg
# {"id":"<64 hex>","duplicate":false}   (HTTP 201; a repeat upload returns 200 and "duplicate":true)

ID=<id from above>

# Tag it, then search
curl -s -X PUT $BASE/items/$ID/tags -H "$AUTH" -d '{"tags":["holiday","2026"]}'
curl -s "$BASE/items?tags=holiday,2026&limit=10" -H "$AUTH"

# Download, then fetch the first KiB only
curl -s $BASE/items/$ID/content -H "$AUTH" -o copy.jpg
curl -s -i $BASE/items/$ID/content -H "$AUTH" -H 'Range: bytes=0-1023' -o /dev/null

# Admin: create a user
curl -s -X POST $BASE/users -H "$AUTH" \
  -d '{"login":"bob","fullName":"Bob","password":"another-pass","isAdmin":false}'

# Admin: warm the thumbnails of the whole library, watch progress, cancel
curl -s -X POST "$BASE/derivatives/warm?size=thumb" -H "$AUTH"
curl -s $BASE/derivatives/warm -H "$AUTH"
curl -s -X DELETE $BASE/derivatives/warm -H "$AUTH"

# Delete the item
curl -s -X DELETE $BASE/items/$ID -H "$AUTH"
```

## Differences from plan 0022

Where [plan 0022](../plan/0022.SERVER.md) and the code differ, this document follows the code:

- Validation failure is `400 BrokenFile`, not 422 (Crow has no 422 status).
- Error `code` vocabulary is generic (`NotFound`, `Conflict`, `Internal`, ...) rather than facade-specific names; `LastAdmin` and `TooManyRequests` are additions.
- `GET /stats` returns `imageCount` and `tagCount` to every user; admins also get `server` request metrics and a `library` metrics snapshot. `GET /metrics` (admin, Prometheus text format) is the "future `/metrics` endpoint" the plan left optional.
- Range responses are capped at 8 MiB each.
- Token validity is re-checked against the user database per request (live revocation, live admin flag).
- A per-IP login throttle (20 failures by default) exists in addition to the per-login one (5); the limits and lockout time are configurable.
- Oversized requests are rejected with `413` from the headers, before the body is read, and the upload body is streamed to a temp file instead of buffered in memory.
- The daemon writes the access log to stderr, as plain text by default or as JSON lines with `access_log_format = "json"` (plan 0022 §12); see [Deployment](DEPLOYMENT.md#access-log). There is no separate error log.
