# Testing: Signed Media URLs (plan 0023 step 9)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §6, §9, §10, §16.1; `docs/plan/0027.TRANSCODING_TESTING.md` §5 (TC-E11, TC-E12), §6 (`auth_media_url_tests`), §7 ("Media lifetime", "Request ambiguity")
**Status**: complete for step 9 (gaps below)
**Coverage**: 14/14 acceptance criteria covered (minting, use without Authorization, rejections, scope, precedence, revocation, expiry/buckets, future bound, ttl 0, `/capabilities`, log leakage incl. nginx, metrics, `mediaUrls` validation, signer unit contract)
**CTest**: `auth_media_url_tests` (50 cases, under 0.1 s); `server_media_url_test` (236 checks, about 17 s, ports 20440–20446 of the 20440–20459 block, labels `e2e;regression`, in `tools/e2e-required-tests.json` lane `regression`). 3 consecutive clean runs after the last change.

## Binding contract (team-lead, 2026-12-04) and t9-dev's additions

- Key `HMAC-SHA256(jwtSecret, "phto media url v1")`; message `content\n<id>\n<login>\n<exp>\n<userCreatedAt>\n<credentialTag>`;
  `sig` = first 16 bytes, base64url, no padding (22 chars), constant-time compare. `credentialTag` = `UserStore::credentialTag()`
  (16 hex, digest of the stored password record).
- `bucket = max(1, min(21600, ttl/4))`, `exp = floor(now/bucket)*bucket + ttl`; valid iff `now < exp && exp <= now + ttl + bucket`
  and the user exists, is enabled, and `createdAt`/credential tag match. ttl 0 disables.
- Accepted only on GET/HEAD `/items/<64 lowercase hex>/content` with **no** `Authorization` header; with one, the media parameters
  are ignored and there is no fallback (an empty-valued header counts as present, team-lead ruling, verified live: Crow keeps it).
  Any duplicate `u`/`exp`/`sig`, a non-canonical `exp` (digits only, no leading zero), any `%00` in the query: 401.
- Minted only via Bearer for the requesting user: `GET /items?mediaUrls=true`, `GET /items/{id}?mediaUrls=true`
  (`true`/`false` only; anything else, a repeat, or an encoded NUL: 400). Relative URL
  `/items/<id>/content?u=<pct-encoded login>&exp=<n>&sig=<22>`; `size`/`format` are not signed.
- Every media 401 is `WWW-Authenticate: Bearer` with the same body as a bare unauthenticated 401. `Referrer-Policy: no-referrer` on every
  content-route response served via a media URL. The query never reaches imagerd's logs.
- Metric `phto_media_url_auth_total{result=ok|expired|invalid|disabled_user}` (also `/stats` `server.media_url_auth_total`): one per attempt
  (GET/HEAD content, no Authorization, at least one of u/exp/sig). Unknown/disabled user (valid login syntax) is checked **before** the signature.

## Method

- **Unit oracle is independent.** `MediaUrlSignerTest.cpp` holds six HMAC vectors computed with Python `hmac`/`hashlib`/`base64` from the spec text
  alone (including `@` in the login, generation 0 and 2^64-1, empty fields, another secret) plus a `sign()` vector for ttl 86400 and ttl 4.
  Time is injected through the `now` argument; nothing sleeps. `CRYPTO_memcmp` cannot be observed from a unit test, so the comparison is
  covered by flipping each of the 22 characters (kills any prefix/short compare) and by the live "truncated to 11 chars" case.
- **Live test** (`test_media_urls.sh.in` + sourced `media_urls_{lib,rejections,lifecycle,logs}.sh.in`, configured to
  `build/server/test/server_media_*.sh`): six daemons share one auth database — A (ttl 86400, transcoding on), B (ttl 0), C (ttl 4, 1 s buckets),
  L (ttl 864000), J (JSON log), S (different `jwt_secret`) — plus nginx on 20446. URLs are mutated by a small Python tool (`murl.py`).
  Fixtures come from `image_make` (1600x1000 JPEG, 1200x800 PNG); thumbs are judged with `image_probe`.
- **Future bound without the key.** Forging a far-future `exp` needs the HMAC key, so the bound is exercised across daemons: a URL minted
  under ttl 864000 is authentic but `exp > now + 86400 + 21600` on daemon A (401, counted as `expired`); a ttl 86400 URL is accepted by the
  ttl 864000 daemon. Secret rotation is the same trick with daemon S (both directions).
- **Deterministic expiry.** Daemon C: ttl 4, bucket 1, `exp = floor(now)+4`. The test polls every 50 ms and proves strictness with
  timestamps: the last 200 *started* before `exp`, the first 401 *ended* at or after `exp`, and the URL lived at least `ttl - bucket` = 3 s.
  About 5 s of wall time.
- **nginx.** The `log_format` is extracted from the ```` ```nginx ```` block of `docs/user/DEPLOYMENT.md` itself (so the documentation is what is
  tested), `nginx -t` accepts it, nginx (`master_process off`, own prefix) proxies media requests to daemon A, and its log has no signature,
  `sig=`, `exp=`, `u=` or `?`. A control `access_log` in nginx's `combined` format in the same config **does** contain the signature, which proves the
  query reached nginx and the oracle is not vacuous. The Caddy snippet is untestable here (no Caddy).

## Test Inventory

### `auth_media_url_tests` (50 cases, 6 files, all ≤ 230 lines)

| File / fixture | Cases | Covers |
|---|---|---|
| `MediaUrlSignerTest.cpp` | 10 | round trip, 22-char base64url shape (last char padding bits zero), determinism, 6 Python vectors, vectors via `sign()` (ttl 86400, ttl 4), key independent of ttl, other secret / off-by-one secrets rejected, empty fields |
| `MediaUrlTamperTest.cpp` | 11 | id, login (8 variants), exp (±1, ±bucket, 0, xor 1), generation (4), credential tag (5), every one of 22 sig characters, non-canonical last char, field-boundary/swap attacks, 24 malformed signatures (length, padding, `+/`, NUL, case-swapped, percent text, non-ASCII), signatures of another user/item, `\n` in a field |
| `MediaUrlExpiryTest.cpp` | 9 | strict `now < exp`, inclusive future bound, Expired vs Invalid precedence (signature first), cross-TTL future bound, huge `exp` no overflow, clock 0 / max, ttl 0 disables (stale URL = Invalid), accessors |
| `MediaUrlBucketTest.cpp` | 10 | bucket table (ttl 1..2^32-1), stable URL across a whole bucket, new bucket = new URL, minimum validity ttl-bucket(+1), maximum ttl, ttl 4 / 1 / 2 / 3 / 8, 6 h cap at ttl 864000 |
| `MediaUrlCredentialTagTest.cpp` | 10 | `UserStore::credentialTag`: 16 lowercase hex, absent = nullopt, stable (also after reopening), changes on `setPassword`, on the same password again (re-salt), on `update(password)`, on delete + recreate; unchanged by enable/disable/promote/rename and `createdAt` unchanged; users differ; tag is not a prefix of the hash |

### `server_media_url_test` (236 checks)

| Section | Checks (approx.) | Criteria |
|---|---|---|
| 1 Minting: both routes, relative `/items/<id>/content?`, exactly `u`,`exp`,`sig`, `u` = requester (bob gets `u=bob`), exp window, 22-char sig, no `size`/`format`, none without the parameter or with `=false`, different users/items differ, identical inside a bucket, a URL cannot mint (both routes), no credentials = 401, `@` in the login round-trips | 24 | TC-E11 |
| 2 Use without Authorization: original (bytes, ETag, no cookie), `zed@home.lan`, PNG item, `size=thumb` (jpeg, 512 px, own ETag, warm = identical), `format=png`, bad size = 400 (not auth), HEAD (also rendition), Range prefix/suffix 206, conditional 304, `Referrer-Policy: no-referrer` on 200/rendition/HEAD/206/304 | 29 | TC-E11 |
| 3 Rejections (each a bare 401, `WWW-Authenticate: Bearer`, body identical to the unauthenticated 401): sig (flipped first/middle/last, truncated by 1, to 11 chars, +1 char, empty, swapped from another item/user, `+/`, padding, hex, `%00`), exp (±1, +1 year, int64 max, overflow, 0, negative, `abc`, empty, trailing junk, hex, **leading zero**, spaces, `+`, `.0`, `1e10`), u (other user, unknown, case, empty, trailing space), id (other item, nonexistent, upper-case), each parameter missing, duplicate u/exp/sig (same value, second garbage, first garbage), HEAD with a bad sig, bare route, bodies never explain the reason | 58 | TC-E11 |
| 4 Scope: the same query on 16 other routes/methods (items, list, tags, users, stats, metrics, capabilities, DELETE/PUT/POST, `/items/{id}/tags`) is 401; POST/PUT/DELETE on the content route never served; item and tags unharmed; trailing slash | 20 | TC-E11 |
| 5 Precedence: six malformed Authorization values (`Bearer garbage`, `Bearer ` , Basic, lower-case scheme, other scheme, token with junk) + valid URL = 401; valid Bearer + valid or tampered URL = 200 (URL ignored); Bearer of bob + URL for the disabled carol = served as bob; media params on another route behave as Bearer; empty-valued `Authorization` header = 401 | 14 | TC-E12 |
| 6 Revocation: carol disable (original, warm rendition, conditional on the warm rendition never 304, conditional on original, Range, HEAD, own Bearer) and re-enable restores; dave delete, same-login same-password recreate (old URL stays dead, new URL differs and works), second cycle a second later; erin password via CLI, and the same password again; frank password via `POST /auth/password`; an untouched user unaffected | 31 | TC-E12 |
| 7 Secret rotation (S) both directions; future bound (L): authentic URL beyond `now+ttl+bucket` = 401, shorter-TTL URL valid on the longer-TTL daemon, exp about 10 days | 8 | TC-E12 |
| 8 ttl 0: `mediaUrls=true` = 200 without `contentUrl` on both routes, `/capabilities` `enabled=false`, a stale URL (also with Range) = 401, Bearer content still served | 6 | TC-E12 |
| 9 `/capabilities`: `enabled=true`, `ttlSeconds=86400` (any user) | 2 | §9 |
| 10 Expiry (ttl 4): capabilities `ttlSeconds=4`, exp window, fresh URL works, dies by itself, strict-now proof from timestamps, lifetime ≥ ttl-bucket, expired rendition and 304 are 401, new URL after expiry, old stays dead | 12 | TC-E12 |
| 11 Log leakage: JSON and text logs record the request (non-vacuous) but not the signature, the tampered signature, `sig=`/`exp=`/`u=`, nor `content?`; ≥ 15 distinct signatures handed out, none in any daemon's stderr/stdout | 11 | TC-E12 |
| 11b nginx with the documented `log_format`: `nginx -t`, proxied 200/200/401/206, exact bytes, Referrer-Policy through the proxy, control log has the signature, documented-format log has none | 11 | TC-E12 |
| 12 Metrics: four series present, `/stats` equals Prometheus, 9 controlled attempts give ok +3 (GET, HEAD, rendition), expired +1, invalid +3, disabled_user +2 and a total of exactly 9 (bare, Bearer, other-route and minting requests not counted), no ids/logins in labels, non-admin 403, media URL cannot read `/stats`/`/metrics` | 10 | TC-E13 |
| 13 `mediaUrls=yes`, `=1`, repeated, empty, `%00` = 400; empty-valued Authorization = 401; `u=alice%00` = 401 | 7 | contract |

## Mutation check (21 mutants plus variants 6a/6b/18b; t9-dev ran M1–M21 in `auth/` and `server/`, test-writer 18b)

Each row: failures in the unit suite / the live test. Every mutant is killed by at least one level.

| # | Mutant | Unit | Live |
|---|---|---|---|
| 1 | compare 11 chars (8 bytes) of the signature | 3 | 1 (sig flipped, last char) |
| 2 | `now > exp` instead of `>=` | 4 | 1 (strict expiry) |
| 3 | no future bound | 6 | 4 |
| 4 | generation not signed | 4 | survives (see gaps) |
| 5 | credential tag not signed | 4 | 5 (erin, frank) |
| 6a | bucket without the floor of 1 | crash (SIGFPE) | survives |
| 6b | bucket without the 6 h cap | 2 | 1 (L: exp about 10 days) |
| 7 | bucket fixed at 21600 | 7 | 6 (expiry group) |
| 8 | no `\n` check in verify | 1 | survives |
| 9 | Authorization guard removed (fallback) | survives | 9 |
| 10 | any `/items/<64hex>…` path accepted | survives | 5 |
| 11 | duplicate `u` takes the first | survives | 2 |
| 12 | no `enabled` check | survives | 9 |
| 13 | leading zero in `exp` accepted | survives | 1 |
| 14 | access log records `raw_url` | survives | 9 |
| 15 | no Referrer-Policy | survives | 6 |
| 16 | ttl 0 still mints | survives | 6 |
| 17 | minter signs for a fixed login | survives | 22 (first attempt with a non-existent login failed everything) |
| 18 | `credentialTag` constant | survives (before the tag tests existed) | 5 |
| 18b | same mutant after `MediaUrlCredentialTagTest` was added | 5 | — |
| 19 | DisabledUser counted as invalid | survives | 3 |
| 20 | Referrer-Policy only on 200 | survives | 2 (206, 304) |
| 21 | nginx snippet uses `$request_uri` | survives | 3 |

Lessons: mutant 18 showed the signer unit tests never touch the user store, so `credentialTag` got its own fixture; M4/M6a/M8 are
only reachable at the signer level (the live test cannot make two accounts with equal credentials) and M9–M21 only live, so both levels
are needed. The first run of mutant 17 used a login that does not exist, which fails everything and proves nothing; the valid run used `alice`.

## Rulings and interpretations

1. **Empty `Authorization:` header** is "present": 401, no fallback (team-lead). Verified live and by mutant 9.
2. **Disable then re-enable** restores old URLs (same generation and credential): asserted, documented policy. **Setting the same password again**
   re-salts the hash and revokes URLs (follows from the credential tag being a digest of the stored record).
3. **`Referrer-Policy`** is asserted only on media-URL responses, not on 401s.
4. **Non-canonical last character** of `sig` (same 16 bytes, padding bits set) is rejected: characterization of the string compare.
5. **Upper-case id**: asserted only as "never served" (the middleware refuses it before routing: 401); percent-encoded ids and a login
   spelled with `%`-escapes (`%61lice`) are not asserted (request-ambiguity item of 0027 §7 left open).
6. HEAD answers `Content-Length: 0` (pre-existing), so HEAD is judged by status, headers and an empty body.

## Progress Log

- **2026-12-04**: Wrote the signer unit tests (40 cases, four files) and the live test (first run 219 passed, 4 failed, all test-side: HEAD
  `Content-Length: 0`, missing 304 body file, a path-name length overflow for long Authorization labels; config needed `threads > max_concurrent +
  max_waiting`). Added the nginx section (team-lead), the leading-zero `exp` and `exp` with spaces cases, then split both suites
  (unit ≤ 230 lines per file; shell: main + four sourced parts) and added `MediaUrlCredentialTagTest` (10 cases) after mutant 18.
  Mutation check as above; final full set of touched tests green (`auth_*`, `server_auth/authz/items/content/users/metrics/access_log_json/transcode`, `server_e2e_runner_test`, `server_media_url_test`).

## Known Gaps

- Constant-time comparison is not observable; reviewed by code reading (`CRYPTO_memcmp` over the 22 characters) and mutant 1.
- Mutants 4 (generation), 6a (floor) and 8 (`\n`) survive the live test by construction; only the unit tests kill them.
- No test of a rotated secret *on one running daemon* (the secret is read at start; rotation is tested as "different daemon, different secret").
- The Caddy snippet is not tested (no Caddy). Browser execution (`<img>`/`srcset`/`<video>` with no Bearer, refresh after expiry) is TC-E14 manual smoke, not done here.
- Percent-encoded ids / logins that decode to a valid login (`%61lice`), repeated `Accept`, and `exp` in the same second as the bucket edge on a live clock are left to the 0027 §7 contract decisions.
- Concurrency (many simultaneous media-URL reads while a user is disabled) is not exercised.
