# Testing: Transcode Negotiation Core (plan 0023 step 1)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §2, §3, §5, §9, §11 (unit-test row), §12 step 1
**Status**: complete
**Coverage**: 11/11 acceptance criteria covered (100%)
**CTest suite**: `transcode_tests` (`transcode/test/`, one executable, `Main.cpp` owns `main()`)

The tests are written from the spec, not from the implementation. `Support.h/.cpp` is the only
file that includes `<transcode/...>` headers; every test goes through that adapter
(`run`, `runRaw`, `parseSize`, `parseFormat`, `sourceFromExtension`).

## Acceptance Criteria

| # | Criterion (plan 0023) |
|---|------------------------|
| 1 | §5.2 table: every source (JPEG, PNG, HEIC, HEIF, NEF, MOV, MP4, AAE) × size × format |
| 2 | `format=original` with `size≠full` is 400 |
| 3 | Video / AAE renditions are 415; full + auto/original is Original |
| 4 | `size=full` + same format is Original; thumb/preview are always derivatives |
| 5 | PNG sources prefer PNG, others JPEG |
| 6 | 406 when `Accept` admits nothing producible |
| 7 | `Vary: Accept` only when `format=auto` was resolved |
| 8 | §5.3 client `Accept` strings give the table's results for HEIC full, NEF full, thumbs |
| 9 | Wildcards never select HEIC/NEF; absent `Accept` = `*/*`; `q=0` excludes |
| 10 | `Accept` is untrusted: odd q/spacing/case, malformed, empty elements, duplicates, huge, garbage — never throws, stays sane |
| 11 | `?size` / `?format` parsing and extension → source format mapping |

## Test Inventory

| Fixture | File | Cases | Criteria |
|---------|------|-------|----------|
| `DecisionTableTest` | `DecisionTableTest.cpp` | 12 | 1–5 (60-row image table with absent Accept and again with three equivalent `Accept`s; video/AAE rules; PNG-vs-JPEG preference; HEIC/NEF never Original without explicit Accept; 406 matrix) |
| `DecisionRulesTest` | `DecisionRulesTest.cpp` | 7 | 2, 6, 7 (Vary true exactly when Accept consulted incl. 406; false for video/AAE/unknown, explicit format, 400; 400-before-415 for every source; explicit format/original ignore Accept; unknown ⇒ 415) |
| `AcceptNegotiationTest` | `AcceptNegotiationTest.cpp` | 23 | 6, 9 (explicit types, q=0, HEIC/NEF only by explicit entry, q does not rank) |
| `AcceptRulingsTest` | `AcceptRulingsTest.cpp` | 7 | 9, 10 (specificity both orders, first duplicate wins, HEIC≡HEIF accepts, malformed elements dropped individually, no valid element ⇒ `*/*`) |
| `BrowserAcceptTest` | `BrowserAcceptTest.cpp` | 8 | 8 (Chrome, Firefox verbatim from §5.3; Safari 17; iOS app; Android app; `fetch` `*/*`; Vary; never 406) |
| `AcceptRobustnessTest` | `AcceptRobustnessTest.cpp` | 14 | 10 (q=0 spellings, spacing, case, parameters, whitespace, malformed q, empty/trailing commas, duplicates, malformed types) |
| `AcceptHostileInputTest` | `AcceptHostileInputTest.cpp` | 9 | 10 (garbage bytes, NULs, quoted values, 1 MiB header, 100 k elements, 200 kB tokens, huge q values, 20 k parameters) |
| `SizeParamTest`, `FormatParamTest`, `SourceExtensionTest` | `ParamParsingTest.cpp` | 23 | 11 (strict case/whitespace/empty, `jpg` ≠ format, extension case/dot, HEIC≡HEIF) |
| `NegotiateRequestTest` | `NegotiateRequestTest.cpp` | 13 | 2, 7, 11 (raw strings, defaults, 400 first, hostile values, Vary) |

116 cases of this suite, plus the developer's 8-case `NegotiationSanityTest` (`SanityTest.cpp`) in the same
executable: `OK (124 tests)`. `Support.h/.cpp` is the adapter (not tests).

## Rulings applied (team-lead, 2026-12-03)

1. Order: parameter parse (400) → kind (415) → negotiation (406). `format=original`+`size≠full` is 400 for every source.
2. Strict lowercase tokens; empty value is 400; absent = default.
3. `Vary: Accept` exactly when Accept was consulted (image source + `format=auto`, incl. 406).
4. Malformed `Accept` elements are dropped individually; no valid element ⇒ `*/*`.
5. Equally specific duplicates: first wins; most specific range wins.
6. HEIC and HEIF are one family; wildcards never select them. Unknown extension ⇒ 415.

## Progress Log

- **2026-12-03**: Suite written from the spec (116 cases in 9 files + adapter), updated for the six rulings, built clean (clang, `-Werror`) and `transcode_tests` passes 124/124 on the first run against `t1-dev`'s implementation. Files split to stay under ~300 lines.

## Known Gaps

- Safari `Accept` string is not verbatim from the plan (the plan only describes it); only the explicit-`image/heic`-before-`image/*` property is asserted.
- `Accept: image/jpeg;q=0.5` style ranking is intentionally not tested (q only gates acceptability).
- Server-level behaviour (headers, status mapping, 304, caching) belongs to step 7 (`server_transcode_test`).

## Update 2026-12-04 (compatibility contract)

`negotiateRequest` with no `size` and no `format` returns the original for every source (Unknown included) and does not
read `Accept` (no `Vary`). `NegotiateRequestTest` now pins this for all sources and six Accept values, adds
`testExplicitFullOrAutoNegotiates` (`size=full` or `format=auto` alone negotiate: HEIC/NEF → JPEG derivative with `*/*`,
original with `image/heic`, 415 for Unknown, `Vary` for images only), and the raw tests that relied on "absent = auto"
use `size=full`. `SanityTest` was adjusted the same way.
