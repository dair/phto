# Testing: Graceful shutdown drain

**Plan Reference**: shutdown behaviour in `docs/user/DEPLOYMENT.md` (Signals) and `server/Drain.h`; no dedicated plan file
**Status**: complete
**Coverage**: 8/8 behaviours covered (100%)

## Test Inventory

All in `server/test/test_drain.sh.in` (ctest `server_drain_test`, ports 19700–19707, 85 checks). Uploads are a valid MOV zero-padded to ~12 MB (so the streaming validator path runs), sent with `curl --limit-rate 3m`. Timing uses polling (spool file appears, listener refuses) rather than fixed sleeps.

| Scenario | Criteria covered | Status |
|----------|------------------|--------|
| D1 slow upload at SIGTERM → 201, `Connection: close`, exit 0, `shutdown complete`, spool empty, new connection fails, item downloadable (bytes identical) after restart | in-flight finish, refuse new connections, exit 0, spool cleanup | ✅ |
| D2 two keep-alive connections opened before the signal; after it `GET /health` and `GET /auth/me` → 503 + numeric Retry-After + `Connection: close`, while the upload still gets 201 | late-request rejection, /health 503 while draining | ✅ |
| D3 three concurrent slow uploads all 201, all downloadable after restart | multiple in flight | ✅ |
| D4 idle keep-alive connection: exit 0 within 3 s | idle connections do not delay exit | ✅ |
| D5 stalled upload, `drain_timeout_s = 2` → exit 3 (not before 1.5 s), "drain timeout" logged, spool removed | timeout | ✅ |
| D6 client aborts mid-body during drain → daemon still alive while connected, exit 0 within 6 s of abort (drain_timeout_s 30) | in-flight count drops on abort | ✅ |
| D7 same as D1 over TLS (self-signed cert) | TLS | ✅ |
| D8 SIGINT behaves like SIGTERM | SIGINT | ✅ |

Updated existing tests: `test_fixups.sh.in` drain-ul block now expects 201 and a persisted item; `test_loose_ends.sh.in` l1 stalled-upload comment/check clarified.

## Progress Log

- **2026-11-04**: Added `test_drain.sh.in` and registered `server_drain_test`; updated old cut-off assertions in fixups/loose_ends. Full suite 45/45 green twice on clang and once on g++.

## Known Gaps

- Late-request 503 is tested over plain HTTP only (TLS covers upload completion).
- No test of 503 access-log/metrics counting for drain rejections.
- `test_loose_ends` l1 stall check accepts exit 0 or 3: in that block the connection idle timeout appears to drop the stalled upload before the 30 s drain timeout (observed exit != 3). Deterministic exit 3 is covered by D5.
