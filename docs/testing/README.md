# Testing Dashboard

Summary of all test coverage docs for the imager project.

Cross-cutting test structure, build/run commands, and conventions live in
[CONVENTIONS.md](CONVENTIONS.md).

| Feature | Doc | Status | Coverage |
|---------|-----|--------|----------|
| Phase B multi-target integration (B6, B7, B8, B10) | [phase-b-multi-target.md](phase-b-multi-target.md) | complete | 5/5 (100%) |
| Metrics primitives (task #10, B4, B9) | [metrics-primitives.md](metrics-primitives.md) | complete | 9/9 (100%) |
| imagestore CLI (0006.UTILITY) | [imagestore-cli.md](imagestore-cli.md) | in-progress | 8/9 (89%) |
| Verbose/Normal output redesign (0016.VERBOSE_OUTPUT) | [verbose-output.md](verbose-output.md) | complete | 22/22 (100%) |
| Server config `[server]`/`[auth]` parsing (0022.SERVER §11, A2) | [server-config.md](server-config.md) | complete | 10/10 (100%) |
| Auth library: PasswordHash + UserStore + TokenService (0022.SERVER §5.1–5.3, B1–B3) | [auth-library.md](auth-library.md) | complete | 21/21 (100%) |
| imageradmin admin CLI (0022.SERVER §5.4, C1) | [imageradmin-cli.md](imageradmin-cli.md) | complete | 9/9 (100%) |
| Untagged items query — DB + facade (0022.SERVER §8 item 1, D1) | [untagged-query.md](untagged-query.md) | complete | 5/5 (100%) |
| Atomic tag replacement — DB + facade + multi-target (0022.SERVER §8 item 2, D2) | [tag-replace.md](tag-replace.md) | complete | 7/7 (100%) |
| Image path accessor — `getImagePath` + `resolveStoredPath` (0022.SERVER §8 item 3, D3) | [image-path.md](image-path.md) | complete | 5/5 (100%) |
| imagerd daemon — health endpoint + graceful shutdown (0022.SERVER §6.6/§12, E1) | [server-daemon.md](server-daemon.md) | in-progress | 3/5 (60%) |
| Server error utilities — `server/Json.{h,cpp}` (0022.SERVER §7, E2) | [server-errors.md](server-errors.md) | complete | 7/7 (100%) |
| Auth endpoints — `POST /auth/login`, `GET /auth/me` (0022.SERVER §6.1, F1) | [auth-endpoints.md](auth-endpoints.md) | complete | 7/7 (100%) |
| Auth authz, throttle, password change (0022.SERVER §6.1/§6.5/§13, F2) | [auth-authz.md](auth-authz.md) | complete | 11/11 (100%) |
| Items upload & fetch — `PUT /items`, `GET /items/{id}` (0022.SERVER §6.2/§7/§9, G1) | [items-upload.md](items-upload.md) | complete | 9/9 (100%) |
| Item content download & delete — `GET /items/{id}/content`, `DELETE /items/{id}` (0022.SERVER §6.2/§7/§14, G3) | [items-content.md](items-content.md) | complete | 8/8 (100%) |
| Item listing — `GET /items` (filters, untagged, pagination) (0022.SERVER §6.2/§7/§14, G2) | [items-list.md](items-list.md) | complete | 8/8 (100%) |
| Per-item tags — `/items/{id}/tags` GET/PUT/POST/DELETE (0022.SERVER §6.3/§7/§14, H1) | [item-tags.md](item-tags.md) | complete | 8/8 (100%) |
| Global tags — `GET/POST /tags`, `DELETE /tags/{name}` (0022.SERVER §6.4/§7/§14, H2) | [tags-global.md](tags-global.md) | complete | 9/9 (100%) |
| Admin user management — `/users` CRUD + last-admin guard (0022.SERVER §6.5/§7/§13, I1) | [users-admin.md](users-admin.md) | complete | 8/8 (100%) |
| Hardening — headers, /stats, validation, body cap, secret file, per-IP throttle (0022.SERVER §6.6/§7/§13, J1) | [hardening.md](hardening.md) | complete | 8/8 (100%) |
| AAE sidecar collision fix — keep-all storage naming, integrity invariant, legacy compat (0010.AAE) | [aae-sidecars.md](aae-sidecars.md) | complete | 8/8 (100%) |
| Native TLS — cert/key validation, HTTPS, min protocol (0022.SERVER §10/§11/§13, J2) | [tls.md](tls.md) | complete | 7/7 (100%) |
| Full API end-to-end journey — all route families, two targets (0022.SERVER §14.3, J3) | [api-e2e.md](api-e2e.md) | complete | 9/9 (100%) |
| Post-0022 fix-ups — startup errors, SIGTERM drain, `/auth/password` throttle (`server_fixups_test`; imageradmin guards in `imageradmin_cli_tests`) | [fixups.md](fixups.md) | complete | 7/7 (100%) |
| Graceful shutdown drain — in-flight uploads finish, late requests 503, exit 0/3 (`server_drain_test`) | [drain.md](drain.md) | complete | 8/8 (100%) |
| Streaming ingest — bounded memory, 8 MB threshold (`ImagerTests` equivalence, `ImagerMemoryTests`, `server_streaming_mem_test`, `imagestore_dryrun_streaming_tests`) | [streaming.md](streaming.md) | complete | 4/4 (100%) |
| Server request metrics — admin `/stats` sections, Prometheus `/metrics` (`server_metrics_test`, 87 checks) | [metrics.md](metrics.md) | complete | 6/6 (100%) |
| Fix step fx2 — HEIC truncation, duplicate id from `addFile`, `--memory-report` shutdown (`ImagerTests`, `server_heic_test`, `imagestore_cli_tests`) | [fixes-fx2.md](fixes-fx2.md) | complete | 3/3 (100%) |
| Transcode negotiation core — `negotiate()`, Accept parsing, param/ext parsing (0023.TRANSCODING §5, step 1; `transcode_tests`) | [transcode-negotiation.md](transcode-negotiation.md) | complete | 11/11 (100%) |
| Transcode pixel primitives — `Image`, `Resampler` (box + Lanczos-3), `Orientation`, `Exif` (0023.TRANSCODING §4.2/§4.4, step 2; `transcode_tests`) | [transcode-pixels.md](transcode-pixels.md) | complete | 12/12 (100%) |
| Transcode JPEG/PNG codecs — probe, memory estimate, DCT-scaled/streaming decode, encoders with presets, ICC/EXIF handling (0023.TRANSCODING §3/§4.1/§4.3-§4.5/§8, step 3; `transcode_tests`) | [transcode-codecs.md](transcode-codecs.md) | complete | 14/14 (100%) |
| Transcode HEIC/NEF decoders — probe, thumbnail/preview selection, libheif/LibRaw decode paths, limits, cancellation (0023.TRANSCODING §4.1/§4.4/§4.5/§8, step 4; `transcode_tests`) | [transcode-heic-nef.md](transcode-heic-nef.md) | complete | 16/16 (100%) |
| Transcode rendition pipeline — plan/run, limits, estimates, orientation, metadata, ICC, fallback, cancellation (0023.TRANSCODING §3/§4/§8, step 5; `transcode_tests`) | [transcode-pipeline.md](transcode-pipeline.md) | complete | 14/14 (100%) |
| Transcode cache, admission, service, negative cache, `[transcode]` config (0023.TRANSCODING §7/§8/§10, step 6; `transcode_tests` +185, `config_tests` +32) | [transcode-service.md](transcode-service.md) | complete | 4/4 (100%) |
| Transcoding in the live server — content negotiation, renditions, 304/Range, errors, purge, eager, drain, `/capabilities`, metrics (0023.TRANSCODING §5/§7.6/§8/§9/§10, steps 7-8; `server_transcode_test`, 859 checks) | [transcode-server.md](transcode-server.md) | complete | 9/9 (100%) |
| Signed media URLs — `auth::MediaUrlSigner`, `UserStore::credentialTag`, minting, scope, precedence, revocation, expiry buckets, log leakage incl. nginx, metrics (0023.TRANSCODING §6/§9/§10/§16.1, step 9; `auth_media_url_tests` 50 cases, `server_media_url_test` 236 checks) | [transcode-media-urls.md](transcode-media-urls.md) | complete | 14/14 (100%) |
| Library warm-up — `POST/GET/DELETE /derivatives/warm`, `TranscodeService::enqueueWarm` backpressure, cancel, drain, priority, metrics (0023.TRANSCODING §8.3/§16.4, step 10; `transcode_tests` +43 cases, `server_warm_test` 296 checks) | [transcode-warm.md](transcode-warm.md) | complete | 16/16 (100%) |
| Transcode resource soak — two 80 s load phases of ~72 distinct JPEG/PNG(Adam7)/HEIC/NEF sources against `imagerd` at default limits, RSS/FD/thread series from `/proc`, plateau across phases, warm-up, aborted clients, drain; plus the single-`Content-Type` check in `server_transcode_test` (0023.TRANSCODING §8/§11, step 11; `server_transcode_soak_test`, 50 assertions, ~230 s, `extended` lane) | [transcode-soak.md](transcode-soak.md) | complete | 8/8 (100%) |
| Interlaced (Adam7) PNG validation — every pass read by the blob and the stream validator; late-pass damage rejected, no libpng warning (`test_validate_png`, `PngAdam7Tests`) | [png-adam7.md](png-adam7.md) | complete | 5/5 (100%) |

[transcoding.md](transcoding.md) is the overview of all transcoding coverage: suites and lanes, counts, mutation totals, sanitizer runs, consolidated known gaps and the status of every TC item of [0027 — Transcoding E2E and Additional Testing](../plan/0027.TRANSCODING_TESTING.md). Open and partial items of that plan are listed there; they are not claimed as coverage.

## End-to-end suite

[End-to-end implementation and scenario map](e2e.md) records plan 0024's new process
journeys, reused coverage, integrity fixes, measured local results and deferred matrices.
Run `python3 tools/run-e2e.py --lane regression` from the project root; the runner
rejects an empty selection or skipped required tests. `smoke`, `extended` and `fault`
selections are also available. A manual provisioned Linux workflow is described
in the follow-up record below; remote execution remains unverified.

[Follow-up E2E coverage](e2e-followup.md) records the additional capacity, mutable-input,
sidecar-failure, admission, canceled-transfer, media/large-file, nginx and runner checks
from plan0025, including open recovery findings and external execution limits.

[Next E2E plan](../plan/0026.E2E_RECOVERY_AND_GAPS.md) audits the 69-test baseline
and defines 27 scenario families, distinguishing known failures that need repair
gates from untested combinations. [Implementation results](e2e-next.md) record
the new checks, reproduced fixes, scale/soak evidence and remaining limitations.
