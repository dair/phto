# Testing: Transcode HEIC and NEF Decoders (plan 0023 step 4)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §4.1 (HEIC and NEF rows, LibRaw and libheif settings), §4.4, §4.5, §8.1,
§8.2, §12 step 4; `docs/plan/0027.TRANSCODING_TESTING.md` §3 (fixtures, independent checks) and TC-U04
**Status**: complete
**Coverage**: 16/16 acceptance criteria covered (100%); one mutant (strict-decoding flag) is unobservable, see Known Gaps
**CTest suite**: `transcode_tests` (`ctest --preset default -R transcode_tests`)

Written from the spec and the team lead's binding decisions, not from the implementation. `HeicNefSupport.h/.cpp` and
`HeicNefDecode.cpp` (with the private `HeicNefInternal.h`) are the only test files that include the HEIC/NEF
`<transcode/...>` headers (`HeicDecoder.h`, `NefDecoder.h`). Fixtures are built, and outputs checked, with **libheif and
LibRaw called directly** (`HeicFixtures`, `NefFixtures`), and with libjpeg for the embedded previews (`RawJpeg`), never with
the production decoders (0027 §3 independence rule).

## Fixtures

| Fixture | Source | What it exercises |
|---------|--------|-------------------|
| `validations/heic/test/fixtures/valid.heic` | committed (iPhone) | primary 3024x4032 (after irot), ONE thumbnail 240x320, 536-byte ICC `prof`, no alpha, no nclx |
| `validations/nef/test/fixtures/valid.nef` | committed (Nikon D40) | raw output 3039x2014, flip 0, `thumbs_list`: [0] bitmap 160x120, [1] JPEG 3008x2000, [2] JPEG 570x375 |
| generated HEIC (`HeicFixtures::buildHeic`) | libheif + x265, quality 100, quadrant pattern | no/one/three thumbnails at 450/512/600/900 px, mismatched aspect, irot/imir 1-8 (primary and thumbnails), conflicting EXIF orientation, ICC (primary and thumbnail), nclx sRGB/P3/BT.2020, ICC + nclx, alpha, odd and tiny sizes |
| `NefFixtures::inspectNef` / `referenceRender` | LibRaw directly | preview JPEG bytes cut by `thumbs_list` offsets; half-size and full renders with the §4.1 settings (camera WB, sRGB, 8-bit, `user_flip = -1`) |

NEF files cannot be generated: every selection branch is exercised through `selectNefSource` with hand-made probes, and the
real file is run through the branches it actually reaches (see "Branches proven on real files").

## Acceptance Criteria

| # | Criterion |
|---|-----------|
| 1 | HEIC selection: the SMALLEST thumbnail with long edge >= target and aspect within 1 % of the primary; Primary otherwise; exact-target, one-below, aspect edges (exactly 1 % accepted), order independence |
| 2 | NEF selection for thumb/preview: smallest JPEG preview with long edge >= target and aspect within 1 % of the raw output; bitmaps ignored; HalfSize if floor(rawLong/2) >= target (ruling), else Full |
| 3 | NEF selection for full: JPEG preview >= 90 % of the raw output in BOTH dimensions (inclusive), else Full (never HalfSize); comparison is flip-aware for portrait files |
| 4 | NEF preview selection carries the smallest sufficient DCT scale (`scaleNum`) for the target |
| 5 | HEIC probe: post-transform primary and thumbnail sizes, thumbnails in file order, alpha, ICC bytes, `wideGamutUntagged`; header-only |
| 6 | NEF probe: raw size, orientation, every `thumbs_list` entry in order with its format; flip 0->1, 3->3, 5->8, 6->6; header-only |
| 7 | HEIC decode: path, decoded size, RGB or RGBA, sink factory called once with the real size/format, pixels match what was encoded (tolerance) and libheif's own decode |
| 8 | HEIC orientation: libheif applies irot/imir exactly once (primary and thumbnails), EXIF inside the file is ignored (no double rotation), reported orientation is Normal |
| 9 | HEIC colour: ICC from the decoded item with fallback to the primary's for a thumbnail, byte-exact; nclx-only P3/BT.2020 sets `wideGamutUntagged`, sRGB/none/ICC does not |
| 10 | NEF preview decode through the JPEG decoder from memory with DCT scaling (scaled size < preview size), pixels equal to libjpeg at that scale, orientation from the flip, pixels not rotated |
| 11 | NEF LibRaw paths (HalfSize/Full): sRGB 8-bit RGB, no ICC, flip applied by LibRaw (orientation Normal), pixels equal to an independent LibRaw render |
| 12 | Limits: pixel and memory limits give `TooLarge` (distinct from `Corrupt`) before any row is pushed; exact pixel count accepted (HEIC primary, NEF raw output) |
| 13 | Missing, empty, garbage, truncated and mismatched-format files give typed `CodecException`s; failure loops leak neither heap nor descriptors |
| 14 | Cancellation is a result, never an error: HEIC before the decode and during row pushes; NEF through LibRaw's progress callback, during row pushes and on the preview path; reusable afterwards; no leaks |
| 15 | Estimates are monotonic in source size and target, ordered Full > HalfSize > Preview and thumbnail < primary, meet the initial §8.1 per-pixel floors, saturate instead of wrapping, SIZE_MAX for an invalid selection |
| 16 | Branches not provable on real files are recorded as gaps (0027 TC-U04) |

## Test Inventory

| Fixture | File | Cases | Criteria |
|---------|------|-------|----------|
| `HeicSelectTest` | `HeicSelectTest.cpp` | 20 | 1 |
| `HeicProbeTest` | `HeicProbeTest.cpp` | 13 | 5 |
| `HeicDecodeTest` | `HeicDecodeTest.cpp` | 21 | 7, 8 |
| `HeicColourTest` | `HeicColourTest.cpp` | 12 | 9 |
| `HeicErrorTest` | `HeicErrorTest.cpp` | 19 | 12, 13 |
| `HeicCancelTest` | `HeicCancelTest.cpp` | 9 | 14 |
| `NefSelectTest` | `NefSelectTest.cpp` | 22 | 2, 4 |
| `NefSelectFullTest` | `NefSelectFullTest.cpp` | 15 | 3, 4 |
| `NefProbeTest` | `NefProbeTest.cpp` | 12 | 6, 13 |
| `NefDecodeTest` | `NefDecodeTest.cpp` | 13 | 10, 11 |
| `NefErrorTest` | `NefErrorTest.cpp` | 17 | 12, 13 |
| `NefCancelTest` | `NefCancelTest.cpp` | 9 | 14 |
| `HeicNefEstimateTest` | `HeicNefEstimateTest.cpp` | 15 | 15 |

197 new cases. Helpers: `HeicFixtures` (libheif builder, independent inspector and reference decoder, hand-written
orientation-to-quadrant table), `NefFixtures` (LibRaw inspector and reference render), `NefSelectCommon.h` (synthetic probes,
independent DCT-scale reference), `HeicTestUtil` (quadrant checks, mean difference), `CodecFixtures` (heap and fd counters).

## Rulings and interpretations encoded

- Binding decisions 1-7 of the team lead's brief are encoded as written.
- "Within 1 %" is inclusive. The HEIC edge is tested exactly (square primary, 606x600 and 594x600 accepted, 607x600 and
  593x600 rejected). The NEF check compares long/short ratios, so only clearly inside/outside cases are asserted.
- NEF previews are compared with the raw output independent of the flip (portrait raw with a landscape stored preview).
- HalfSize rule (lead ruling): `floor(rawLong / 2) >= target` (conservative; the 3039 px fixture's half output is 1519 px). Boundary tested at raw 2t-1 / 2t / 2t+1, and the real forced HalfSize decode is checked to be within [floor, ceil] of rawLong/2.
- HEIC decoding is STRICT (lead ruling, as the ingest validator): truncated files and destroyed stream starts are `Corrupt` with no sink created; strict applies to thumbnail items too. Random byte damage inside an HEVC slice is NOT detected by libheif/libde265 (decodes with no warning) and is a gap.
- NEF aspect/90 % comparison uses long/short, independent of the flip (lead ruling): a stored-portrait preview of a flipped raw qualifies.
- Thumbnail colour (ruling): a thumbnail without its own colour info inherits the primary's ICC or nclx wide-gamut flag; an ICC suppresses the flag.
- LibRaw `flip` values other than 0, 3, 5, 6 map to identity (ruling).
- Error mapping (ruling): a readable empty or short file is `Corrupt` in both decoders; random garbage is `Corrupt` or `Unsupported`, never `OpenFailed`; a missing file or a directory is `OpenFailed`; a file without read permission is `OpenFailed` (skipped as root).
- Limits (ruling): the HEIC memory cap yields `TooLarge` (libheif's `max_total_memory` alone does not enforce it; the block-size limit does); the NEF pixel cap is a SOURCE cap compared against the unhalved raw size on every path (Preview, HalfSize, Full).

## Branches proven on real files vs only on synthetic probes

| Branch | Real committed file | Synthetic / generated |
|--------|--------------------|-----------------------|
| HEIC thumb target 512: no qualifying thumbnail -> Primary | yes (iPhone, thumbnail 240x320; also the exact boundary 320/321) | yes |
| HEIC qualifying thumbnail (at / above target), smallest of several, aspect edges | no | generated files + `selectHeic` tables |
| HEIC forced Thumbnail(0): real thumbnail decode, ICC (536 B) matches libheif, pixels match libheif | yes | yes |
| HEIC forced Primary (12 MP): size, ICC bytes, pixels vs libheif, orientation Normal | yes | yes (all 8 irot/imir, conflicting EXIF) |
| HEIC nclx wide gamut, alpha, ICC fallback / own thumbnail ICC | no | generated |
| NEF thumb(512) -> Preview[2] (smallest of two JPEG previews; bitmap [0] ignored) | yes | yes |
| NEF preview(2048) -> Preview[1] with DCT scale 6/8 (decoded 2256x1500 < 3008x2000) | yes | yes |
| NEF full -> Preview[1] (3008x2000 >= 90 % of 3039x2014) | yes | yes (exact 90 % edges) |
| NEF forced HalfSize and Full (LibRaw): size, sRGB 8-bit, orientation Normal, pixels vs LibRaw reference, cancel via progress callback | yes (forced) | - |
| NEF HalfSize / Full as the SELECTED path, aspect rejection, 90 % rejection, 1 % edge | no | `selectNefSource` tables only |
| NEF flips 3 / 5 / 6 | no (file has flip 0) | `orientationFromFlip` table only; the LibRaw "flip applied by LibRaw" path is not exercised with a rotated file |

## Progress Log

- **2026-12-03**: Suite written against the binding decisions and the headers (`HeicDecoder.h`, `NefDecoder.h`). 188 cases.
- **2026-12-03**: First run 536/542: the 6 failures were 3 library issues (HEIC `maxMemoryBytes` not enforced by libheif's `max_total_memory` - fixed by also tightening `max_memory_block_size`; NEF HalfSize ignored the pixel cap; empty NEF reported `OpenFailed`) and 3 test-side mistakes (damage and truncation hit the thumbnail data, not the primary's, so those tests now use a primary-only file; a stale ceil assumption). Lead rulings applied: HEIC strict, HalfSize floor, nclx inheritance, flips -> identity, stored-portrait preview qualifies.
- **2026-12-03**: Green after fixes: `transcode_tests` 544 cases pass (clang, `-Werror`).
- **2026-12-03**: Lead's error-mapping and source-cap rulings added (+9 cases): empty/short -> Corrupt, directory/missing/unreadable -> OpenFailed (both decoders), pixel cap on Preview/HalfSize/Full. Found a flaky LibRaw result (missing file reported as TooLarge after earlier calls in the same process, uninitialised size) that `t4-dev` fixed with a deterministic pre-check; `t4-dev` removed its overlapping `DecoderSanityTest`. Final: `transcode_tests` 549 cases green.
- **2026-12-03**: Mutation check (14 mutants applied at once, restored from backup): 13 caught, 1 unobservable (see below). Final run green after restore.

## Mutation check

| # | Mutation | Caught by |
|---|----------|-----------|
| 1 | HEIC selection picks the largest thumbnail | `HeicSelectTest` smallest/order/skip/preset tests |
| 2 | HEIC aspect check dropped | `HeicSelectTest` aspect tests (mismatch, 1 % edges, portrait) |
| 3 | NEF selection picks the largest preview | `NefSelectTest` smallest/order, D40 documented previews |
| 4 | NEF aspect check dropped | `NefSelectTest` aspect tests, `NefSelectFullTest::testAspectMismatchRejectsALargePreview` |
| 5 | NEF full 90 % -> 80 % | `NefSelectFullTest` one-column / one-row / portrait edges |
| 6 | `orientationFromFlip(5)` -> 6 | `NefProbeTest::testLibRawFlipMapsToTheExifOrientation` |
| 7 | HEIC pixel/memory limits ignored | `HeicErrorTest` pixel, memory, TooLarge-not-Corrupt, no-row tests |
| 8 | LibRaw Cancelled thrown as Corrupt | `NefCancelTest` (4 cases) |
| 9 | HEIC `ignore_transformations = 1` | `HeicDecodeTest` transform tests, committed-iPhone decodes |
| 10 | `scaleNum` always 8 | `NefSelectTest` scale tests, `NefDecodeTest` DCT-scaling tests |
| 11 | HEIC thumbnail ICC fallback removed | `HeicColourTest::testThumbnailWithoutItsOwnProfileUsesThePrimarys` |
| 12 | libheif context leaked | `HeicCancelTest` and `HeicErrorTest` leak loops |
| 13 | LibRaw `half_size` never set | `NefDecodeTest::testHalfSizePathMatchesTheLibRawReference` |
| 14 | HEIC `strict_decoding = 0` and decode warnings ignored | NOT caught: libheif/libde265 gave identical results for strict and non-strict on every damage pattern tried (truncation and destroyed stream starts fail both ways; random slice bytes decode silently both ways) |


## Known Gaps

- Real NEF flips other than 0 (3, 5, 6), HalfSize and Full as the SELECTED path, aspect rejection and the 90 % edge are only
  covered through `selectNefSource` / `orientationFromFlip` with synthetic input; the LibRaw paths are run on the real file by
  forcing the selection. No rotated NEF exists, so "LibRaw applies the flip" is unproven.
- The real HEIC has a thumbnail below 512 px only: the "qualifying thumbnail" branch is proven on generated files.
- No real HEIC with irot/imir other than the iPhone's, nclx-only wide gamut, alpha or HDR input; these are generated.
- Random byte damage inside an HEVC slice is not detected by libheif/libde265 even in strict mode (no error, no warning), so
  "corrupted payload -> Corrupt" is asserted only for truncation, destroyed stream starts and zeroed payloads. Mutant 14
  (strict flag off) is therefore not observable by any test.
- The HalfSize width depends on when LibRaw reads `half_size` (1519 vs 1520 for the 3039 px fixture); tests accept
  [floor, ceil] and compare pixels over the common area.
- Limits are not asserted on the NEF preview path (only the LibRaw paths and, per `NefDecoder.cpp`, the shared source cap) nor
  on a HEIC thumbnail decode with a pixel limit between thumbnail and primary size.
- Peak RSS, wall time and thread count are step 5 (plan 0027 TC-R01). A full 6 MP LibRaw demosaic takes ~2-10 s; the NEF
  suites run it a handful of times (no leak loop uses the Full path except the 4-poll cancel loop).
