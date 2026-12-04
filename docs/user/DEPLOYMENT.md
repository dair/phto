# Deployment and Operations

How to build, configure, run, and operate the `imagerd` HTTP(S) daemon. The endpoints are documented in the [REST API Reference](API.md); design rationale is in [plan 0022](../plan/0022.SERVER.md).

## Contents

- [Build](#build)
- [Configuration reference](#configuration-reference)
- [JWT secret](#jwt-secret)
- [First admin bootstrap](#first-admin-bootstrap)
- [Running imagerd](#running-imagerd)
- [Native TLS](#native-tls)
- [Reverse proxy](#reverse-proxy)
- [Large uploads and memory](#large-uploads-and-memory)
- [Rendition memory](#rendition-memory)
- [Backups and multiple targets](#backups-and-multiple-targets)
- [Logging](#logging)
- [Monitoring](#monitoring)
- [Access log](#access-log)
- [Troubleshooting](#troubleshooting)

## Build

The server needs everything the library needs ([Getting Started](getting-started.md)) plus:

| Dependency | Debian/Ubuntu package | Integration |
|------------|----------------------|-------------|
| asio (standalone) | `libasio-dev` | system, located by Crow's bundled `Findasio.cmake` |
| cpp-jwt | `libcpp-jwt-dev` (pulls in `nlohmann-json`) | system, `find_package(cpp-jwt CONFIG REQUIRED)` |
| OpenSSL | `libssl-dev` | system, `find_package(OpenSSL REQUIRED)`; used for TLS, SHA-256, PBKDF2 |
| Crow v1.2.1.2 | none | downloaded by CMake FetchContent at configure time (needs network access once) |

```bash
apt-get install libasio-dev libcpp-jwt-dev libssl-dev
cmake --preset default
cmake --build --preset default
```

Build output is under `build/` (see `CMakePresets.json`). The relevant executables are `imagerd` (the daemon, built from `server/`) and `imageradmin` (user administration CLI). Crow is configured without Boost (`CROW_USE_BOOST=OFF`) and with `CROW_ENABLE_SSL`.

## Configuration reference

`imagerd` and `imageradmin` read one TOML file, once at startup (no hot reload; restart to apply changes). The `[[targets]]` and `[file_size_limits]` sections are shared with the offline tools, see the [Configuration Guide](configuration.md). The daemon adds `[server]`, `[auth]` and `[transcode]`. All are optional at parse time, but `[auth]` needs a database path and a secret in practice.

### `[server]`

| Key | Type | Default | Notes |
|-----|------|---------|-------|
| `bind` | string | `"0.0.0.0"` | Listen address. Use `"127.0.0.1"` behind a reverse proxy. |
| `port` | integer | `8443` | 1..65535, otherwise a config error. |
| `tls` | boolean | `false` | Serve HTTPS natively. See [Native TLS](#native-tls). |
| `tls_cert` | string (path) | empty | PEM certificate or full chain. Required when `tls = true`. |
| `tls_key` | string (path) | empty | PEM private key. Required when `tls = true`. |
| `threads` | integer | `0` | Worker threads; `0` means `std::thread::hardware_concurrency()`. |
| `max_upload_mb` | integer | `4096` | Cap for `PUT /items`, in MiB; must be > 0. Over the cap gives `413 TooLarge` before the body is read. |
| `trusted_proxies` | array of strings | `[]` | IPv4/IPv6 addresses or CIDRs of reverse proxies whose `X-Forwarded-For` is trusted. Empty means the header is ignored. An invalid entry is a startup error (exit 2). See [Reverse proxy](#reverse-proxy). |
| `access_log` | boolean | `true` | One log line per request on stderr. See [Access log](#access-log). |
| `access_log_format` | string | `"text"` | `"text"` (eight-field line) or `"json"` (one JSON object per line). Any other value is a startup error (exit 2). Only matters when `access_log = true`. See [Access log](#access-log). |
| `drain_timeout_s` | integer | `30` | Seconds to wait for in-flight requests (including uploads still sending their body) on `SIGINT`/`SIGTERM` before forcing exit `3`. Also sent as `Retry-After` on the `503` answers during the drain. Range 1..3600. See [Running imagerd](#running-imagerd). |

### `[auth]`

| Key | Type | Default | Notes |
|-----|------|---------|-------|
| `database` | string (path) | empty | SQLite file holding users. Created with its schema on first open, so its directory must exist. Required for `imagerd` and `imageradmin`: an explicitly empty `database = ""` is a config error, and an absent one is refused at startup (SQLite would otherwise silently open a throwaway temporary database). Separate from the per-target image databases. |
| `jwt_secret_file` | string (path) | empty | Preferred. Takes precedence over `jwt_secret`. See [JWT secret](#jwt-secret). |
| `jwt_secret` | string | empty | Inline secret. Discouraged: the config file is then a secret. |
| `token_ttl_seconds` | integer | `43200` (12 h) | Must be > 0. |
| `issuer` | string | `"phto"` | JWT `iss`; tokens with a different issuer are rejected. Changing it invalidates all tokens. |
| `pbkdf2_iterations` | integer | `310000` | PBKDF2 iterations for new password hashes; must be >= 1000. Existing hashes keep working. |
| `lockout_seconds` | integer | `900` | Login throttle window and lockout duration; also the `Retry-After` value on `429`. Range 1..86400. |
| `max_login_failures` | integer | `5` | Failures per login name before lockout. Range 1..1000. |
| `max_ip_failures` | integer | `20` | Failures per client IP before lockout. Range 1..100000. |
| `media_url_ttl_s` | integer | `86400` | Lifetime of [signed media URLs](API.md#signed-media-urls) (`<img>`/`srcset`/`<video>` access without a Bearer header); `0` disables them (no `contentUrl` is minted, `/capabilities` reports `mediaUrls.enabled = false`, and `u`/`exp`/`sig` requests get `401`). URLs are valid for at least `ttl - min(6 h, ttl/4)`. They are keyed from the JWT secret, so rotating the secret revokes them all; deleting or disabling a user or changing the password revokes that user's. Range 0..31536000. See [Media URLs and proxy logs](#media-urls-and-proxy-logs). |

### `[transcode]` (rendition cache)

Plan 0023. Serves `thumb`/`preview` renditions and format conversion on `GET /items/{id}/content` (see [API](API.md#get-itemsidcontent)). **Transcoding is off until `enabled = true` is set**: an absent section, or a section without `enabled`, leaves it disabled (originals are still served; renditions answer `406`). Offline tools (`imagestore`, `imageradmin`) ignore the section.

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `enabled` | boolean | `false` | Master switch. When `true`, `cache_dir` is required. |
| `cache_dir` | string (path) | empty | Derivative cache. Must exist, be a writable directory, and must not lie inside (or contain) any target root; the comparison uses canonical paths with symlinks resolved. Layout `<cache_dir>/r1/<id[0:2]>/<id>.<preset>.<jpg\|png>` and `<cache_dir>/tmp/`. |
| `cache_max_mb` | integer | `20480` | Cache size cap. Above it, and every 10 minutes, the oldest files (by mtime) are deleted down to 90 % of the cap. Range 1..16777216. |
| `max_concurrent` | integer | `2` | Concurrent transcode jobs. Range 1..64. |
| `max_waiting` | integer | `4` | Requests allowed to queue for a slot; a full queue answers `503`. Range 0..256. `max_concurrent + max_waiting` must be less than the effective `[server].threads` (0 = number of CPUs). |
| `wait_timeout_ms` | integer | `10000` | How long a request waits for a slot or for a running identical job. Range 1..600000. |
| `job_timeout_ms` | integer | `30000` | A job running longer is cancelled and counted `Failed` (remembered for 10 minutes). Range 1..3600000. |
| `max_memory_mb` | integer | `1024` | Memory budget shared by running jobs. Range 1..1048576. |
| `max_source_megapixels` | integer | `100` | Larger sources are `413`. Range 1..10000. |
| `eager_thumbnails` | boolean | `true` | Generate the `thumb` preset in the background after an upload. |

Startup checks (`imagerd` exit `2` with a `Config [transcode]:` message): a missing/unwritable/non-directory `cache_dir`, a `cache_dir` that overlaps a target root, and the `max_concurrent + max_waiting < threads` rule. The cache is trusted on read: a cache file that is a regular file is served without re-validation, so a truncated or tampered file is served until it is evicted or purged. Only publication is atomic (temporary file, `fdatasync`, `rename`; no directory fsync).

A value outside its range, or of the wrong type, makes `imagerd` exit `2` with an `imagerd:` message naming the key. A cache directory that cannot be prepared at startup exits `2` with `imagerd: transcode error:`.

**Sizing pointers.**

- *Cache disk:* about 35-50 KB per 512 px thumb and 0.4-0.6 MB per preview; thumbs of 400 000 photos are about 20 GB (the `cache_max_mb` default). Put `cache_dir` on a different filesystem from the targets if you can; losing it costs CPU, never data.
- *Threads:* a rendition runs synchronously on the request's worker thread, so keep `max_concurrent + max_waiting` well below `[server].threads` (enforced at startup); at least one worker always stays free for health checks, listings and cache hits.
- *Memory:* `max_memory_mb` is shared by running jobs on top of the upload decode budget; see [Rendition memory](#rendition-memory). A 45 MP NEF `full` demosaic needs about 1 GiB, which fits the default budget only when it runs alone.
- *Eager thumbnails:* with `eager_thumbnails = true` a background worker generates `thumb` after each new image upload when no request is waiting; imports through `imagestore` do not trigger it, so the first view of such images generates lazily.
- *Warm-up of an existing library:* see [Warming an existing library](#warming-an-existing-library).
- *Shutdown:* a draining server lets renditions that are already running finish (the drain waits for them within `drain_timeout_s`, so keep it at least as long as `job_timeout_ms` if you want slow jobs to complete). Requests still waiting for a slot, and new requests that would need to generate, get `503 Retry-After: 2`; cache hits are still served. Pending eager thumbnails are dropped and a running warm-up is cancelled. After the drain the service cancels anything still running as a backstop and joins its threads; after a forced exit only files in `<cache_dir>/tmp/` can be left, and the next start removes them.

### Warming an existing library

Renditions are generated lazily, so after you **enable `[transcode]` on a library that already has photos** (or after bulk `imagestore` imports, which do not trigger eager thumbnails) the first grid view of every image generates its thumbnail on demand and a burst can answer `503`. Run a warm-up once instead; it fills the cache in the background:

```bash
# as an admin
curl -s -X POST "https://photos.example/derivatives/warm?size=thumb" -H "Authorization: Bearer $TOKEN"
# 202 {"state":"running","size":"thumb","scanned":0,"queued":0,...}
curl -s https://photos.example/derivatives/warm -H "Authorization: Bearer $TOKEN"      # progress
curl -s -X DELETE https://photos.example/derivatives/warm -H "Authorization: Bearer $TOKEN"   # cancel
```

- `size=thumb` (default) or `preview`; `full` is not offered. Run `thumb` first; `preview` is about ten times larger on disk, so add it only if you want it (it must still fit in `cache_max_mb`, or eviction removes files you just made).
- **Interactive traffic has priority.** The warm-up runs through the same single background worker as eager thumbnails, which takes a job only when no request is waiting for a rendition slot. It does not disturb browsing; it also goes slower while people browse, and the bounded queue (half of it is reserved for uploads) never grows.
- **Time.** One job runs at a time: about 0.03-0.2 s per JPEG or NEF thumbnail, 0.5-0.7 s per HEIC or large PNG ([measurements](#rendition-memory)), so roughly 5-10 images per second for a JPEG library and 1-2 per second for a HEIC library: 100 000 JPEG photos take about 3-6 hours, 100 000 HEIC photos about a day. Watch `generated` in the status body (or `phto_transcode_warm_generated_total`) and the cache size (about 35-50 KB per thumb).
- A second `POST` while it runs answers `409` (check the status first). A restart (or a drain) cancels the run and forgets its state; a repeated warm-up is cheap, because renditions that are already cached are skipped without decoding the source.
- `failed` counts renditions that could not be generated (corrupt sources, over the limits); they are remembered for 10 minutes and answer `500`/`413` on request as usual.

### Example

```toml
[[targets]]
root     = "/mnt/disk1/images"
database = "/mnt/disk1/imager.db"

[[targets]]
root     = "/mnt/disk2/images-backup"
database = "/mnt/disk2/imager.db"

[server]
bind          = "127.0.0.1"
port          = 8443
max_upload_mb = 8192

[auth]
database        = "/var/lib/imager/auth.db"
jwt_secret_file = "/etc/imager/jwt.secret"
```

## JWT secret

Tokens are HS256, so anyone holding the secret can mint admin tokens. Requirements enforced by `imagerd` (`server/main.cpp`):

- `jwt_secret_file` must exist, be a regular file, and not be readable by "other" (`chmod 600` or `640`). Symlinks are followed by `stat`.
- One trailing newline is stripped; everything else counts, so avoid trailing spaces.
- At least 32 bytes after trimming, whether from the file or from `jwt_secret`.

Generate one:

```bash
umask 077
openssl rand -base64 48 > /etc/imager/jwt.secret
chmod 600 /etc/imager/jwt.secret
```

Rotating the secret invalidates every issued token; users must log in again.

## First admin bootstrap

There is no self-service registration. Create the first admin from the shell with `imageradmin`, using the same config file. The auth database is created if needed.

```bash
imageradmin /etc/imager/imager.toml user add alice "Alice Example" --admin
```

The command prompts twice for the password on the terminal (read from `/dev/tty`, no echo). For scripts, read one line from stdin:

```bash
printf '%s\n' "$PASSWORD" | imageradmin /etc/imager/imager.toml user add alice "Alice Example" --admin --password-stdin
```

All subcommands:

```
imageradmin <config.toml> user add    <login> <full name> [--admin] [--password-stdin]
imageradmin <config.toml> user del    <login>
imageradmin <config.toml> user passwd <login> [--password-stdin]
imageradmin <config.toml> user enable  <login>
imageradmin <config.toml> user disable <login>
imageradmin <config.toml> user promote <login>
imageradmin <config.toml> user demote  <login>
imageradmin <config.toml> user list   [--offset N] [--limit N]
```

Exit codes: `0` success, `1` usage error, `2` config/auth/database error (user not found, duplicate, ...). `imageradmin user add` and `passwd` apply the same field rules as the REST API (login 1..64 of `[A-Za-z0-9._@-]`, full name 1..255 bytes, password 8..1024 bytes); a violation prints `Error: <rule>` and exits `1`. `user del`, `disable` and `demote` apply the same last-admin guard as the REST API: removing, disabling or demoting the last enabled admin prints `Error: Cannot ...` and exits `2` without changing anything (`add --admin` and `promote` are unaffected, so bootstrap and recovery still work). `imageradmin` can run while `imagerd` is up, since both use SQLite with locking; changes take effect on the next request (tokens are re-checked per request).

`imageradmin` does not validate login characters the way `POST /users` does (`[A-Za-z0-9._@-]`, 1..64). Stick to that set so users can also be managed over REST.

Other users are normally created over REST by an admin ([API](API.md#post-users)).

## Running imagerd

```bash
imagerd /etc/imager/imager.toml
```

Exactly one argument is accepted. Startup order: parse config, load and check the JWT secret, open the image databases and user database, register routes, set up TLS, start the signal watcher, then listen. On success it prints to stderr:

```
imagerd: serving HTTP on 127.0.0.1:8443
```

(`HTTPS` when `tls = true`.) Check it:

```bash
curl http://127.0.0.1:8443/health
# {"status":"ok"}
```

**Signals.** `SIGINT` and `SIGTERM` are blocked in every thread and consumed by one watcher thread via `sigwait()`, so no code runs in signal-handler context. On a signal the daemon prints `imagerd: signal N, draining (up to 30s)` (the number is `[server].drain_timeout_s`), closes the listening socket (new connections are refused) and keeps serving what is already running:

- A request is in flight from the moment its headers are complete. That includes an upload whose body is still arriving. In-flight requests, including streamed downloads and slow uploads, finish normally; their responses carry `Connection: close`, so keep-alive connections are closed after the response.
- A request whose headers complete after the signal (for example on an existing keep-alive connection) is answered `503 ServiceUnavailable` with `Retry-After: <drain_timeout_s>` and `Connection: close`, without its body being read. `GET /health` also returns `503` during the drain, so a load balancer stops routing to the instance.
- When nothing is in flight, the daemon stops, destroys the facade (closing the databases), prints `imagerd: shutdown complete` and exits `0`. Idle keep-alive connections do not delay this; they are dropped.
- If requests are still in flight when `[server].drain_timeout_s` (default 30; 1..3600) expires (a client that stopped reading a download or stalled mid-upload), the daemon prints `imagerd: drain timeout, forcing exit`, removes the upload spool files and exits `3`. A client that disconnects mid-upload stops counting as in flight at once.
- An upload whose client stops sending is dropped by Crow's per-connection timeout, so the drain usually still ends with exit `0`. Exit `3` happens only when `drain_timeout_s` is shorter than that timeout or a request is genuinely still running.
- TLS behaves the same way.
- The drain-time `503` answers are access-logged and counted as 5xx in `GET /metrics` and `GET /stats` (no latency sample), so a burst of 503s around a restart is expected.

There is no reload on `SIGHUP`; restart for config changes. The login throttle counters are in memory and reset on restart.

**systemd stop timeout.** systemd sends `SIGKILL` after `TimeoutStopSec` (default 90 s on most distributions, but often overridden). Set `TimeoutStopSec` to at least `drain_timeout_s` plus a margin (for example `drain_timeout_s + 10`), otherwise systemd can kill the daemon before it finishes draining or before it logs the drain timeout.

**Exit codes:** `0` clean shutdown, `1` wrong argument count, `2` startup error (config, secret, TLS, database open, bind), `3` requests were still in flight when `drain_timeout_s` expired on shutdown (a drain that finishes in time exits `0`).

Example systemd unit:

```ini
[Unit]
Description=phto imagerd
After=network.target

[Service]
User=imager
ExecStart=/usr/local/bin/imagerd /etc/imager/imager.toml
Restart=on-failure
# At least drain_timeout_s (default 30) plus a margin
TimeoutStopSec=40
# Uploads are spooled to the temp dir; give it room (see Large uploads)
PrivateTmp=false
# LibRaw (NEF transcoding) starts one OpenMP thread per core; see Rendition memory
Environment=OMP_NUM_THREADS=2

[Install]
WantedBy=multi-user.target
```

## Native TLS

Set in `[server]`:

```toml
tls      = true
tls_cert = "/etc/imager/server.crt"
tls_key  = "/etc/imager/server.key"
```

Requirements, all checked at startup (failure exits `2` with `imagerd: TLS error: ...`):

- Both paths set; both are regular files.
- `tls_key` is not readable by "other" (`chmod 600`).
- `tls_cert` is PEM; it may be a single certificate or a full chain with the leaf first.
- `tls_key` is PEM and matches the certificate.

Minimum protocol is TLS 1.2 (SSLv2/v3 disabled). Certificates are loaded once; renewal needs a restart. Self-signed certificate for testing:

```bash
openssl req -x509 -newkey rsa:3072 -nodes -days 365 -subj "/CN=imager.lan" \
  -keyout server.key -out server.crt
chmod 600 server.key
curl --cacert server.crt https://imager.lan:8443/health
```

## Reverse proxy

Alternative to native TLS, and the recommended setup if you need ACME certificates, HTTP/2, or request spooling. Run `imagerd` with `bind = "127.0.0.1"` and `tls = false` and let the proxy face the network. Plain HTTP on a non-loopback address exposes bearer tokens and passwords.

Caddy:

```
imager.example.lan {
    request_body {
        max_size 8GB
    }
    reverse_proxy 127.0.0.1:8443
}
```

nginx:

```nginx
server {
    listen 443 ssl;
    server_name imager.example.lan;
    ssl_certificate     /etc/ssl/imager.crt;
    ssl_certificate_key /etc/ssl/imager.key;

    client_max_body_size 8g;      # keep in line with max_upload_mb
    proxy_request_buffering off;  # stream the upload to imagerd, don't buffer twice
    proxy_read_timeout 600s;

    location / {
        proxy_pass http://127.0.0.1:8443;
        proxy_set_header Host $host;
    }
}
```

Caveats:

- **`X-Forwarded-For` is ignored unless you configure `trusted_proxies`.** By default `imagerd` uses the TCP peer address for the per-IP login throttle and the access log, so behind a proxy every client appears as `127.0.0.1`, and the per-IP limit applies to all users together: an attacker spraying wrong passwords can lock out the whole IP bucket. List your proxy to fix this:

  ```toml
  [server]
  trusted_proxies = ["127.0.0.1", "::1"]   # addresses or CIDRs, e.g. "10.0.0.0/8"
  ```

  If the TCP peer is in the list, `imagerd` walks `X-Forwarded-For` from right to left, skipping entries that are themselves trusted; the first untrusted entry is the client. A malformed or empty entry, or a chain made only of trusted addresses, falls back to the peer address. The header is never trusted from a peer that is not listed. Make sure the proxy overwrites or appends to `X-Forwarded-For` (nginx: `proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;`), and never list addresses that clients can reach directly.
- The proxy must pass `Range`, `If-None-Match` and `ETag` unchanged for resumable downloads and caching.
- The server does not read `X-Forwarded-Proto` or `Host`.

### Media URLs and proxy logs

[Signed media URLs](API.md#signed-media-urls) carry their credential (`sig`) in the query string of `/items/<id>/content`. `imagerd` never logs query strings (its access log and Crow's logs record the path only), but proxies usually do, which would turn the proxy log into a list of working capabilities for up to `media_url_ttl_s`. Log the path without the query, at least for content URLs.

nginx: `$request` and `$request_uri` contain the query, `$uri` does not. Use a custom format and never `$args`/`$is_args`/`$query_string`/`$request_uri`/`$request`:

```nginx
log_format phto '$remote_addr - $remote_user [$time_local] "$request_method $uri $server_protocol" '
                '$status $body_bytes_sent "-" "$http_user_agent" $request_time';
access_log /var/log/nginx/phto.access.log phto;
```

The query is dropped for every route here; that is the simplest safe choice. Also keep `error_log` at `error` or higher: `info` and `debug` print request URIs.

Caddy (**untested: verify against your Caddy version**): remove the query from the logged URI with the `query` filter on `request>uri` (or delete the whole field):

```
imager.example.lan {
    log {
        format filter {
            wrap json
            request>uri query {
                delete u
                delete exp
                delete sig
            }
        }
    }
    reverse_proxy 127.0.0.1:8443
}
```

`imagerd` adds `Referrer-Policy: no-referrer` to responses served through a media URL; do not override it. Other places that can retain URLs: CDN/WAF logs, browser history, and screenshots or pasted links, so keep `media_url_ttl_s` as short as your clients' refresh cycle allows.

## Large uploads and memory

Stock Crow buffers the whole request body before any handler runs. `imagerd` builds Crow with a small patch (`third_party/crow/crow-body-sink.patch`, applied by CMake at configure time; a second patch, `crow-remote-ip.patch`, makes the client address available while the URL is parsed) that adds a header filter and a body sink, so the body is no longer buffered. Policy lives in `server/Upload.cpp`.

- **Early rejection.** The limit is checked when the headers arrive: `max_upload_mb` for authenticated `PUT /items`, 64 KiB for every other route. A larger `Content-Length` gets `413 TooLarge` with `Connection: close` without the body being read. Chunked bodies are cut off with `413` once they pass the limit.
- **Streaming spool.** An authenticated upload is written to `phto-upload-XXXXXX` in the system temp directory (`$TMPDIR`, else `/tmp`) in 64 KiB blocks, then ingested via `Imager::addFile`. The temp file is deleted on every path: success, error, client abort and forced exit. The temp directory needs free space of at least the largest concurrent uploads, and `/tmp` on tmpfs counts against RAM.
- **Memory is bounded per upload, independent of file size.** `Imager::addFile` loads files of 8 MB or less into memory in one piece; larger files use the streaming pipeline in chunks of at most 4 MB (plan 0017). File I/O per upload is therefore up to 8 MB (in-memory files), or for streamed files one 4 MB chunk in the hash pass and then a 4 MB buffer per `[[targets]]` root while writing (the roots are written in parallel; `imager/FileStorage.cpp:179`). With two targets that is about 12 MB at most. The validator's decoder memory comes on top of that while the file is validated, on both paths, and depends on the image or video, not on the file size:

  | Format | Estimated decoder memory per upload |
  |--------|-------------------------------------|
  | JPEG, baseline | under 1 MB |
  | JPEG, progressive | about 3-6 bytes per pixel (70-140 MB at 24 MP) |
  | PNG | under 1 MB (row by row) |
  | HEIC | about 60-80 MiB per concurrent decode at 12 MP, measured with the malloc arena cap (see [Memory and malloc arenas](#memory-and-malloc-arenas)); larger images scale with pixel count (estimate) |
  | NEF | raw sensor buffer, width x height x 2 bytes (about 12 MB at 6 MP, about 90 MB at 45 MP) |
  | MOV/MP4 | about 20-50 MB at 1080p H.264, 50-100 MB at 4K, more for HEVC or 10-bit |
  | AAE | negligible |

  Apart from the HEIC row, these figures are estimates from reading the code, not measurements. Measured runs ([plan 0018 log](../logs/memory.md)): 8 MOV files (718 MB total) peaked at 75 MiB RSS; JPEG/PNG/MOV imports plateau at about 88 MiB RSS at `--jobs 1` and 136 MiB at 8 jobs; NEF at 83-145 MiB at `--jobs 1` and 231 MiB at 8; large streamed JPEGs (up to 9 MB) peaked at about 120 MiB at 8 jobs. Per concurrent upload, budget about `12 MB + the format's decoder memory` (the 12 MB assumes two targets; for streamed files use `4 MB x number of targets` instead, and 8 MB for files that fit in memory). Peak server memory is that times the number of uploads running at once, which `threads` bounds, plus the base process. Two format limits follow from this: an `.aae` sidecar above 8 MB is rejected with `TooLarge` even if `[file_size_limits]` allows more, and a format without a stream validator is rejected with `UnsupportedFormat` above 8 MB. Rejected requests (413, 401) close the connection.
- Uploads still arriving at shutdown are allowed to finish within `drain_timeout_s`. A large upload that cannot finish in time is cut off (exit `3`) and its temp file removed, so size `drain_timeout_s` for your slowest expected upload. See [Signals](#running-imagerd).
- Downloads do not buffer the file: full responses are streamed in 16 KiB chunks. Range responses buffer up to 8 MiB each.

A reverse proxy limit (`client_max_body_size`, `request_body max_size`) is still worthwhile, but is no longer needed to protect RAM from a declared oversized body.

### Memory and malloc arenas

HEIC decoding (libheif + libde265) uses worker threads that allocate large plane/tile buffers. With glibc's default of up to 8 x cores per-thread malloc arenas, those arenas retain and fragment the freed buffers, so resident memory grows far beyond the decoded image (about 1.0-1.35 GiB at `--jobs 1` and 1.7-2.0 GiB at the default jobs for a 3024x4032 test fixture, although one decoded image is about 37 MB). This is arena retention, not a leak: the memory is reusable and stops growing once the cap is applied.

`imagestore` and `imagerd` therefore cap glibc to 2 arenas at startup (`imager/MallocTuning.h`, `mallopt(M_ARENA_MAX, 2)`, glibc only). Measured on 800 distinct 12 MP HEIC files with two targets:

| Setting | Before the cap | With the cap |
|---------|----------------|--------------|
| `--jobs 1` | 1.0-1.35 GiB | about 145-165 MiB |
| default jobs (8) | 1.7-2.0 GiB | about 560-610 MiB |

Throughput is unchanged (5 files/s at `--jobs 1`, 14 files/s at 8 jobs). Budget roughly 60-80 MiB per concurrent HEIC decode of a 12 MP image after the cap; an all-HEIC workload at the default 8 jobs needs about 600 MiB in total.

To override the cap, set the `MALLOC_ARENA_MAX` environment variable (for example `Environment=MALLOC_ARENA_MAX=4` in the systemd unit). If it is set, the built-in cap is not applied. Raising it bought nothing measurable here: in a single-thread decode loop, 4 arenas used about 150 MiB and 8 used about 200 MiB, against about 110 MiB at 2.

### Rendition memory

Image renditions (`thumb`, `preview`, `full` derivatives, [plan 0023](../plan/0023.TRANSCODING.md)) decode the source on the thread that handles the request (or the background thumbnail worker). They are separate from the validator decodes above and add to them. Each job reserves its **estimate** from the memory budget before it decodes (`transcode::planRendition`; the same figure becomes the libheif `max_total_memory` and LibRaw `max_raw_memory_mb` limit after a safety margin of 25 % + 8 MiB, capped at the budget). A source over `max_source_megapixels`, or an estimate over the whole budget, is `TooLarge`.

Measured with `transcode_measure` (one plan + run per process, `transcode/tools/`): peak RSS growth (`ru_maxrss` after minus before planning), wall time on an 8-core machine, maximum thread count seen by a 2 ms sampler (it counts the main thread and the sampler, so a single-threaded job reads 2). `capMallocArenas()` was applied as in `imagerd`. Sources: synthetic files from `transcode_genfixtures` (smooth gradients plus noise; JPEG q90, PNG zlib level 3, HEIC x265 q70 without thumbnail), the repository's `valid.heic` (3024x4032, 48 tile grid) and `valid.nef` (Nikon D40, 3037x2014 raw, 6.1 MP). Sizes in MiB; `ratio` = estimate / measured.

| Source | Path | Preset -> output | Estimate | Measured | Ratio | Time (ms) | Threads |
|--------|------|------------------|---------:|---------:|------:|----------:|--------:|
| JPEG baseline 24 MP | DCT-scaled | thumb -> JPEG | 4.4 | 2.2 | 2.0 | 82 | 2 |
| | | preview -> JPEG | 27.2 | 17.8 | 1.5 | 479 | 2 |
| | | full -> JPEG | 210.2 | 82.1 | 2.6 | 138 | 2 |
| | | full -> PNG | 210.2 | 104.1 | 2.0 | 4132 | 2 |
| JPEG progressive 24 MP | DCT-scaled | thumb -> JPEG | 141.7 | 70.1 | 2.0 | 195 | 2 |
| | | preview -> JPEG | 164.6 | 77.9 | 2.1 | 585 | 2 |
| | | full -> JPEG | 347.5 | 139.5 | 2.5 | 242 | 2 |
| PNG RGB 24 MP | row decode | thumb -> PNG | 3.7 | 1.9 | 1.9 | 518 | 2 |
| | | preview -> PNG | 26.7 | 15.0 | 1.8 | 2444 | 2 |
| | | full -> PNG | 209.5 | 103.5 | 2.0 | 4181 | 2 |
| | | full -> JPEG | 209.5 | 82.0 | 2.6 | 311 | 2 |
| PNG Adam7 RGBA 12 MP | whole image | thumb -> PNG | 56.0 | 47.5 | 1.2 | 466 | 2 |
| | | preview -> PNG | 90.3 | 59.3 | 1.5 | 2180 | 2 |
| | | full -> PNG | 192.1 | 93.2 | 2.1 | 2623 | 2 |
| HEIC 12 MP (x265) | primary | preview -> JPEG | 132.5 | 87.1 | 1.5 | 1380 | 3 |
| | | full -> JPEG | 208.9 | 110.1 | 1.9 | 498 | 3 |
| HEIC 48 MP (x265) | primary | preview -> JPEG | 441.7 | 335.6 | 1.3 | 4469 | 3 |
| | | full -> JPEG | 827.8 | 427.3 | 1.9 | 1957 | 3 |
| `valid.heic` 12.2 MP (grid) | primary (no usable thumbnail) | thumb -> JPEG | 108.4 | 90.3 | 1.2 | 674 | 51 |
| | | preview -> JPEG | 134.1 | 90.2 | 1.5 | 1456 | 51 |
| | | full -> JPEG | 212.0 | 107.8 | 2.0 | 504 | 51 |
| `valid.nef` D40 6.1 MP | embedded preview | thumb -> JPEG | 3.8 | 3.1 | 1.2 | 28 | 2 |
| | | preview -> JPEG | 27.5 | 19.1 | 1.4 | 440 | 2 |
| | | full -> JPEG | 55.4 | 21.8 | 2.5 | 31 | 2 |
| | LibRaw `half_size` (forced) | preview -> JPEG | 54.0 | 29.5 | 1.8 | 122 | 9 |
| | LibRaw full demosaic (forced) | preview -> JPEG | 108.1 | 86.5 | 1.25 | 847 | 9 |
| | | preview -> JPEG, `OMP_NUM_THREADS=2` | 108.1 | 78.2 | 1.4 | 872 | 3 |
| | | full -> JPEG | 136.9 | 86.3 | 1.6 | 239 | 9 |
| 45.4 MP NEF (8256x5504), **extrapolated** from the D40 | embedded preview, `thumb`/`preview` | | depends on the preview size, not the raw size (D40: 3008x2000 preview) | about 20 | | | |
| | LibRaw `half_size` | thumb / preview -> JPEG | 209 / 232 | about 157 | 1.3-1.5 | | |
| | LibRaw full demosaic | thumb / preview -> JPEG | 610 / 633 | about 580 | 1.05-1.1 | | |
| | LibRaw full demosaic | full -> JPEG | 1001 | about 580 | 1.7 | | |

How the estimate behaves and where it is conservative:

- **Calibration.** The initial constants were 6 B per HEIC pixel, 13 B per NEF full-demosaic pixel and 1 B per Adam7 byte. The measurements showed the 48 MP HEIC preview (352 MB against 319 MB) and the real 12 MP HEIC thumbnail case (95 MB against 77 MB) above the estimate. Now: HEIC 9 B per decoded pixel (11 with alpha; measured 7.3-7.8), NEF full demosaic 14 B per raw pixel (measured 13.2-13.4), Adam7 PNG the decoded image plus 12.5 %. Every measured case is at or below its estimate.
- **Cases above 2x.** Progressive JPEG assumes the coefficient array of 4:4:4 (6 B per pixel); the files measured were 4:2:0 (3 B per pixel), so a 4:4:4 progressive JPEG would use about twice what was measured. `full` derivatives (and previews that reach the source size) assume an orientation copy plus an encode buffer as large as the raw image (`finishBytes`); a measured Normal-orientation JPEG output needs one raw copy and a few MB.
- **NEF at 45 MP is extrapolated, not measured** (no such file was available): linear in raw pixels from the D40 (13.2 B per pixel for demosaic, about 3.4 B for `half_size`). The full-resolution NEF derivative (full demosaic at 45 MP, estimate about 1.0 GiB) just fits the default 1024 MiB budget; give the budget headroom if you expect it. Most recent bodies embed a full-size preview, which avoids this path.
- **10-bit and 16-bit HEIC** were not measured (the encoder here only writes 8-bit); libheif uses 16-bit planes for them. The library limit (estimate x 1.25 + 8 MiB) turns an underestimate into `TooLarge` instead of unbounded memory.
- **Time.** Resampling 12 MP to 2048 px takes about 0.9 s of the HEIC preview time and PNG deflate dominates the `full -> PNG` rows.

Threads and the OpenMP setting:

- LibRaw in Debian is built with OpenMP, and without a limit `dcraw_process` starts one worker per core: 9 threads (main, sampler and 7 workers) on the 8-core test machine for `half_size` and full demosaic. **Set `OMP_NUM_THREADS=2`** (the unit above): the same demosaic then ran with 3 threads, the same speed (847 ms against 872 ms) and 8 MiB less memory. libgomp reads the variable before `main()`, so it cannot be set from code. Embedded-preview NEF, JPEG, PNG and 12-48 MP HEIC from a single image use no extra threads (HEIC: 1 decoding thread, 3 threads in total with the sampler).
- **Tiled (grid) HEIC files such as iPhone photos start about one thread per tile**: `valid.heic` (48 tiles) reached 51 threads although each job asks libheif for one decoding thread. Memory was the same as for a single-image HEIC (7.7 B per pixel), but the thread count means two concurrent jobs can have around 100 threads; `ulimit -u` / `TasksMax=` should not be set too low (systemd's default `TasksMax` is far above this).

## Backups and multiple targets

Each `[[targets]]` entry is a full replica: files are written to every root and metadata to every target database, all-or-nothing with rollback. Putting targets on separate disks protects against a single disk failure. It is not a backup: deletes and corruption are replicated too.

- The user database (`[auth].database`) is separate and is not replicated. Back it up on its own; it is small.
- Back up each target root and database. For the SQLite files, stop `imagerd` or use `sqlite3 <db> ".backup <dest>"`; do not copy a live database file with `cp`.
- Keep the config file and JWT secret out of the media backups or encrypt them.
- If a target is lost, restore the files and database for that target from a good replica before starting `imagerd`; targets are expected to be identical. See [Storage and Data Model](storage.md).
- Run only one writer per set of targets. `imagestore` and `imagerd` pointed at the same `[[targets]]` at the same time is not a supported setup: the write lock that serializes ingest and delete is in-process, so two processes bypass it. Sidecar handling is hardened (a process never deletes a stored AAE file that another database row still references), but concurrent writers can still leave targets inconsistent. Stop `imagerd` before a bulk `imagestore` import, or import through the API.

## Logging

`imagerd` writes to stderr only; use systemd/journald or redirect. Contents:

- Startup line `imagerd: serving ... on <bind>:<port>`, error lines prefixed `imagerd:`, and `imagerd: shutdown complete`.
- One [access log](#access-log) line per request (unless `access_log = false`). Crow's own per-request INFO lines are suppressed.
- Handler error lines such as `GET /stats: count failed (database error)` or `PUT /items: cannot spool upload to temp file`. Handlers log the cause of every 500 here, because the response body is only `internal error`.
- Tokens, passwords and Authorization headers are not logged.

Request and pipeline metrics are not in the log; see [Monitoring](#monitoring).

## Monitoring

`imagerd` keeps request and pipeline metrics in memory (no persistence; counters reset on restart) and exposes them to admins in two forms:

- `GET /metrics`: Prometheus text format, for scraping. Metric names start with `phto_`; labels are `method`, `route` (a template such as `/items/{id}`, never the concrete path) and `status_class`.
- `GET /stats`: the same data as JSON, in the `server` and `library` sections that only admins receive.

Both are admin-only: the bearer token must belong to a user with `isAdmin` true, or the endpoint answers `403`. Everything else is covered in [`GET /metrics`](API.md#get-metrics) and [`GET /stats`](API.md#get-stats).

Tokens expire after `[auth].token_ttl_seconds` (12 h by default), so a scraper needs a token it can renew. Either set a long `token_ttl_seconds` (this applies to every user's tokens) or refresh the token file on a schedule. Create a dedicated admin user for it so it can be disabled independently; a disabled or demoted user's token stops working immediately.

```bash
# Obtain a token for a dedicated admin user and store it where Prometheus can read it
curl -s -X POST https://photos.example.org/auth/login \
  -H 'Content-Type: application/json' \
  -d '{"login":"prometheus","password":"..."}'
# copy the token field from the response into /etc/prometheus/phto.token (mode 0600)
```

Example `prometheus.yml` scrape job:

```yaml
scrape_configs:
  - job_name: phto
    scheme: https
    metrics_path: /metrics
    authorization:
      type: Bearer
      credentials_file: /etc/prometheus/phto.token
    static_configs:
      - targets: ["photos.example.org:8443"]
```

Older Prometheus versions use `bearer_token_file: /etc/prometheus/phto.token` instead of the `authorization` block. For plain HTTP on loopback use `scheme: http`; do not send tokens over plain HTTP across a network.

Notes:

- Behind a reverse proxy, scrape the daemon directly or make sure the proxy forwards `/metrics` and the `Authorization` header; do not expose `/metrics` publicly.
- Each scrape is an authenticated request and shows up in the [access log](#access-log) and in `phto_http_requests_total` (`route="/metrics"`).
- `phto_process_resident_memory_bytes` and `..._peak_bytes` read `/proc/self/status` and are `0` on systems without it; use them with the figures in [Large uploads and memory](#large-uploads-and-memory).
- `phto_http_rejected_total{reason="unauthorized"}` and `phto_logins_total{result="failure"}` are the useful signals for alerting on credential guessing.

## Access log

With `[server].access_log = true` (the default), `imagerd` writes one line to stderr per request, after the response has been produced:

```
<YYYY-MM-DDTHH:MM:SSZ> <client-ip> <login|-> <METHOD> <path> <status> <bytes|-> <ms>ms
```

| Field | Meaning |
|-------|---------|
| time | UTC, ISO 8601 |
| client-ip | The [client IP](#reverse-proxy) (peer address, or the `X-Forwarded-For` client for a trusted proxy) |
| login | Authenticated login, or `-` for unauthenticated requests |
| path | Request path without the query string (so [media URL](API.md#signed-media-urls) signatures are never logged); spaces and non-printable bytes are written as `\xHH` |
| status | HTTP status code |
| bytes | Response bytes, or `-` if unknown |
| duration | Time spent handling the request, in milliseconds |

A line always has exactly eight space-separated fields, and lines from different threads never interleave. `Authorization` headers, cookies, tokens, passwords and request bodies are never logged. Set `access_log = false` to turn it off. The text format carries no request id; use the JSON format for that.

### JSON format

Set `access_log_format = "json"` to get one compact JSON object per line on stderr instead (default is `"text"`, unchanged):

```toml
[server]
access_log = true
access_log_format = "json"
```

An illustrative line (values are examples; the structure comes from `server/AccessLog.cpp`):

```json
{"ts":"2026-10-31T21:05:03.123Z","client_ip":"203.0.113.7","login":"alice","method":"GET","route":"/items/{id}","path":"/items/9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08","status":200,"bytes":48213,"duration_ms":12.345,"request_id":"3f2a9c1e7b4d4a0e8c55d1f06a7b9e21"}
```

| Field | Type | Meaning |
|-------|------|---------|
| `ts` | string | UTC, RFC 3339 with milliseconds |
| `client_ip` | string | The [client IP](#reverse-proxy), as in the text format |
| `login` | string or `null` | Authenticated login; `null` for unauthenticated requests |
| `method` | string | HTTP method |
| `route` | string | Route template, the same label as in the [metrics](#monitoring) (`/items/{id}`, ...), or `"other"` for unmatched paths |
| `path` | string | Request path without the query string |
| `status` | number | HTTP status code |
| `bytes` | number | Response bytes; always a number, `0` for an empty body (the text format prints `-` instead) |
| `duration_ms` | number | Handling time in milliseconds with microsecond resolution (three decimals). Requests rejected early show `0.000` |
| `request_id` | string | See [Request ids](#request-ids) |

Fields appear in this order. Strings escape `"` and `\`, write control bytes as `\u00XX`, replace invalid UTF-8 with U+FFFD, and are truncated with `…` after 2048 bytes, so a hostile path cannot break or forge a line. Headers, tokens, passwords, query strings and bodies are never logged. Each line is written with a single `write(2)` under a mutex, so lines do not interleave.

Example: show slow requests and count status codes with `jq` (use `fromjson?` to skip any non-JSON lines such as startup messages):

```bash
imagerd config.toml 2>&1 >/dev/null | jq -R 'fromjson? | select(.duration_ms > 500) | {ts, route, status, duration_ms, request_id}'
```

Any collector that parses JSON lines from stderr/journald works the same way; index `request_id` and `route` for lookups.

### Request ids

Every response carries an `X-Request-Id` header, including early rejects such as `413` and `401` on `PUT /items`. If the client (or your reverse proxy) sends `X-Request-Id` matching `^[A-Za-z0-9._-]{1,64}$`, it is used as is; otherwise `imagerd` generates a 32-character hex id. Have the proxy forward or set the header to correlate proxy logs with `imagerd` logs. The id appears only in the JSON access log.

**Unmatched routes.** Requests whose path matches no route are answered by Crow while it is still parsing the request line, so their log line has these limits: `client_ip` is the direct peer address (`X-Forwarded-For` is not parsed yet, so behind a trusted proxy it is the proxy's address); an inbound `X-Request-Id` is ignored and a generated id is used in both the log and the response header; `duration_ms` is `0.000`. Everything else is as for other requests.

The server writes no separate error log of its own; Crow's error lines on stderr are unchanged.

## Troubleshooting

Startup messages from `server/main.cpp` and `server/App.cpp`. Exit code is shown in parentheses.

| Message | Cause and fix |
|---------|---------------|
| `Usage: imagerd <config.toml>` (1) | Wrong number of arguments. |
| `imagerd: config error: ...` (2) | TOML parse failure or invalid value: no `[[targets]]`, duplicate root or database, `port` outside 1..65535, `max_upload_mb`/`token_ttl_seconds` <= 0, `pbkdf2_iterations` < 1000, `drain_timeout_s`, `lockout_seconds`, `max_login_failures` or `max_ip_failures` out of range, an invalid `trusted_proxies` entry, wrong value type. The message names the key. |
| `imagerd: cannot stat jwt_secret_file: <path>` (empty secret, exit 2) | The file does not exist or its directory is not traversable. |
| `imagerd: jwt_secret_file must be a regular file not readable by others (chmod 600): <path>` | Mode has the world-read bit, or it is a directory/device. `chmod 600`. |
| `imagerd: cannot open jwt_secret_file: <path>` | The daemon user lacks read permission. |
| `imagerd: no JWT secret configured (set [auth].jwt_secret_file)` (2) | No secret, or an empty one, from `jwt_secret_file` or `jwt_secret`. |
| `imagerd: JWT secret must be >= 32 bytes (got N)` (2) | The secret is present but short. |
| `imagerd: no auth database configured (set [auth].database)` (2) | `[auth].database` is absent. (`database = ""` is rejected earlier as a config error.) |
| `imagerd: config error: Config [transcode]: ...` (2) | An enabled `[transcode]` section failed its checks: `cache_dir` missing, not a directory, not writable, or equal to, inside or containing a target root; or `max_concurrent + max_waiting` not less than the effective `[server].threads`. The message names the path or the numbers. |
| `imagerd: transcode error: ...` (2) | The cache directory could not be prepared at startup (permissions, full disk). |
| `imagerd: cannot open storage: ...` (2) | A `[[targets]]` root or database could not be opened. |
| `imagerd: TLS error: tls = true requires [server].tls_cert and [server].tls_key` (2) | One of the paths is unset. |
| `imagerd: TLS error: tls_cert is missing or not a regular file: <path>` / `tls_key is missing ...` | Wrong path, or a directory. |
| `imagerd: TLS error: tls_key must not be readable by others (chmod 600): <path>` | Fix the key's mode. |
| `imagerd: TLS error: cannot load tls_cert <path>: <openssl error>` | Not PEM, or a corrupt file. |
| `imagerd: TLS error: cannot load tls_key <path>: <openssl error>` | Not PEM, or an encrypted key (passphrases are not supported). |
| `imagerd: TLS error: tls_key does not match tls_cert: ...` | Key and certificate are from different pairs. |
| `imagerd: TLS error: cannot set minimum TLS version: ...` | OpenSSL build problem. |
| `imagerd: cannot open auth database <path>: <reason>` (2) | `[auth].database` directory missing or not writable. |
| `imagerd: server error: ...` (2) (bind failure: address in use / permission denied) | Another process holds the port, or ports < 1024 need privileges. |

Runtime symptoms:

| Symptom | Cause |
|---------|-------|
| Every request returns `401 Unauthorized` after a restart | The secret or `issuer` changed, so old tokens fail. Log in again. |
| A user gets `401` mid-session | The account was deleted or disabled (tokens are re-checked on every request). |
| `429 TooManyRequests` on login or `POST /auth/password` | Throttle (shared counters); wait `Retry-After` (`[auth].lockout_seconds`, default 900 s) or restart the daemon. Behind a proxy see [Reverse proxy](#reverse-proxy). |
| `413 TooLarge` on small JSON | Body over 64 KiB. |
| `400 BrokenFile` on upload | The file failed validation; see [Supported Formats](formats.md). |
| `500 Internal` | Read the stderr log for the cause. |
| `406 NotAcceptable` on `GET /items/{id}/content?size=thumb` | `[transcode]` is not enabled (`GET /capabilities` shows `image.enabled: false`), or the `Accept` header admits neither `image/jpeg` nor `image/png`. |
| `503` with `Retry-After: 2` on content | All rendition slots and the wait queue are busy (`phto_transcode_waiting`, `phto_rendition_requests_total{result="busy"}`), usually after enabling transcoding on a large library or a bulk import. Run the [warm-up](#warming-an-existing-library); raise `max_concurrent` only if CPU and `max_memory_mb` allow, and keep `max_concurrent + max_waiting` below `[server].threads`. |
| `500` on one image rendition, repeated for 10 minutes | The decode failed (damaged file); the failure is remembered. The log line names the id. The original is still served. |
| `413 TooLarge` on a rendition, original downloads fine | Source over `max_source_megapixels` or its estimated memory over `max_memory_mb`. |
| `415 UnsupportedFormat` on `?size=thumb` | The item is a video or AAE sidecar; video renditions are not implemented. |
| Disk fills under `cache_dir` | The cache is bounded by `cache_max_mb` (evicted when it passes the cap and every 10 minutes); `phto_derivative_cache_bytes` shows the size. Anything under `cache_dir/tmp/` is left over from a forced exit and is removed on the next start. |
| Browser images fail with `401` | `<img>` cannot send `Authorization`; use [signed media URLs](API.md#signed-media-urls). `phto_media_url_auth_total{result="expired"}` rising means URLs are refreshed too rarely. |
