# Testing: Transcode Rendition Pipeline (plan 0023 step 5)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §3, §4.1 (incl. "As implemented in step 4"), §4.3, §4.4, §8.1, §12 step 5;
`docs/plan/0027.TRANSCODING_TESTING.md` §3 and TC-U05
**Status**: complete (TC-R01 resource measurements are done by the developer's tools, not by this suite)
**Coverage**: 14/14 acceptance criteria covered (100%); known gaps listed below
**CTest suite**: `transcode_tests` (`ctest --preset default -R transcode_tests`), 658 cases in total, 109 of them new in step 5

Written from the spec and the team lead's six binding decisions, not from the implementation. `PipelineSupport.h/.cpp` is the
only test code that includes the pipeline headers (`Pipeline.h`, `types/Pipeline*.h`, `types/Rendition*.h`) plus the private
`HeicNefInternal.h` helpers (temp files, exception capture). Fixtures and output checks use libjpeg/libpng (`RawJpeg`,
`RawPng`), libheif (`HeicFixtures`, `PipelineHeicDamage`) and LibRaw (`NefFixtures`) directly, never the production codecs
(0027 §3 independence rule). Renditions are decoded and their JPEG markers / PNG chunks walked independently.

## Fixtures

| Fixture | Source | Used for |
|---------|--------|----------|
| quadrant pattern (4 flat colours, asymmetric) | `PipelineFixtures` on `RawJpeg`/`RawPng`/libheif | JPEG baseline/progressive/gray/CMYK(Adobe), PNG RGB/RGBA/gray/gray+alpha/16-bit/Adam7/palette, HEIC with/without thumbnail, EXIF 1-8 / irot+imir 1-8 |
| `validations/heic/test/fixtures/valid.heic` | committed (iPhone) | 3024x4032, 240x320 thumbnail (below 512: primary path), 536-byte ICC; compared with libheif's own decode on a coarse 4x4 grid |
| `validations/nef/test/fixtures/valid.nef` | committed (Nikon D40) | raw 3039x2014 flip 0, previews [1] 3008x2000 / [2] 570x375; compared with the preview JPEG decoded by libjpeg |
| damaged HEIC thumbnail / primary | `PipelineHeicDamage` | test-only `iloc` parser locates the item's coded data, libheif gives the item ids, the first 16 bytes are set to 0xFF (strict decode of that item fails with "Unexpected end of file"); libheif itself verifies the fixture (thumbnail fails, primary decodes) |
| damaged NEF previews | zeroed 64 bytes in the middle of both embedded JPEGs (offsets found by searching LibRaw's preview bytes) | real-file NEF fallback to LibRaw half-size / full |
| header-patched bombs | `patchPngDims`, `patchJpegDims` | 60000x60000, 65536x65536 (2^32 px), 262144x16384, JPEG 65500x65500 declared by tiny files |

## Acceptance Criteria

| # | Criterion |
|---|-----------|
| 1 | Every source (JPEG baseline/progressive/gray/CMYK, PNG RGB/RGBA/gray/gray+alpha/16-bit/Adam7/+ICC, HEIC with usable / too-small thumbnail, without thumbnail, with ICC, real HEIC, real NEF) x thumb/preview/full x jpeg/png: size, format, components, quality, mode, 4:2:0, pixels |
| 2 | Target sizes: thumb 512, preview 2048 via `targetSize` on the decoded size, never upscaled, full = decoded size (NEF full via the 90 % preview = the preview's size) |
| 3 | Orientation after resize: EXIF 1-8 JPEG and PNG, irot/imir 1-8 HEIC (primary and thumbnail items), EXIF inside HEIC ignored and never double-rotated; every output upright |
| 4 | Metadata: outputs carry only JFIF + ICC (JPEG) or IHDR/IDAT/IEND + iCCP (PNG); EXIF/GPS/XMP/IPTC/COM/tEXt/zTXt/tIME/pHYs do not survive (byte-level search for planted markers) |
| 5 | Encoding: JPEG q80 baseline / q85 progressive / q90 baseline (luma table equals libjpeg's scaled table), 4:2:0, JFIF, no Adobe; PNG 8-bit, non-interlaced, channel layout kept, gray stays gray, 16-bit/palette -> 8-bit and pixel-exact at source size, RGBA composited on white for JPEG and alpha kept for PNG |
| 6 | ICC passes through byte for byte (JPEG multi-chunk 65516/65520/150000 bytes, PNG, HEIC primary profile, also on the thumbnail path); a profile libpng rejects is dropped and reported (`iccDropped`); HEIC nclx P3/BT.2020 without profile sets `wideGamutUntagged`, sRGB or profiled does not |
| 7 | Pixel cap boundary exact (`cap = w*h` passes, `cap = w*h - 1` is TooLarge at plan time) for JPEG, PNG, HEIC and NEF (raw size); product is 64-bit (65536x65536 PNG, 262144x16384 PNG, 65500x65500 JPEG); truncated bodies give TooLarge, not Corrupt (header only) |
| 8 | A PNG / JPEG declaring 60000x60000 is TooLarge at plan time in under a second with less than 64 MiB peak RSS growth (forked child, `getrusage`) |
| 9 | Memory budget: `estimate == budget` passes, `estimate - 1` is TooLarge at plan time, before any decode; 1 KiB budget rejects every source/preset/format; defaults 100 MP / 1 GiB |
| 10 | Estimate properties: grows with source size (JPEG, PNG, Adam7, HEIC), covers the plain output buffer, progressive JPEG > baseline, Adam7 > plain and >= the whole image, thumb <= preview <= full, deterministic. Constants are not pinned |
| 11 | `DecodePath` through the pipeline (planned == taken on healthy files, `fellBack` false): JpegScaled, Png, HeicThumbnail only for thumb with a usable thumbnail, HeicPrimary otherwise, NefPreview for thumb/preview/full of the real NEF; forced NEF HalfSize/Full through the seam render correctly and match LibRaw |
| 12 | Fallback: Corrupt HEIC thumbnail -> primary (`fellBack`, orientation kept, PNG and JPEG); damaged NEF previews -> LibRaw half-size (thumb) / full (preview, full); pure selections table (`heicFallbackSelection`, `nefFallbackSelection` at the floor(raw/2) boundary); TooLarge (thumbnail over the pixel cap), OpenFailed (source vanished after plan), Cancelled and a fallback whose estimate exceeds the budget never fall back |
| 13 | Cancellation is a status, never an exception, with no bytes, at poll 1 / 2 / half / last-1 / last for every source; immediate cancel stops after one poll; a poll exists after the last row and before the encode; k beyond the last poll completes with identical bytes; a cancelled job leaves no state behind |
| 14 | Errors are typed `CodecException`s without bytes (missing -> OpenFailed, garbage/truncated/mismatched format -> Corrupt, non-image `SourceFormat` -> InvalidArgument); leak loops (heap < 768 KiB growth, descriptors flat) over error, limit, cancel, fallback and success paths |

## Test Inventory

| Fixture | File | Cases | Criteria |
|---------|------|-------|----------|
| `PipelineMatrixTest` | `PipelineMatrixTest.cpp` | 13 | 1, 2, 5, 6, 11 |
| `PipelineHeicNefTest` | `PipelineHeicNefTest.cpp` | 6 | 1, 2, 6, 11 |
| `PipelinePngExactTest` | `PipelinePngExactTest.cpp` | 5 | 5 |
| `PipelineOrientationTest` | `PipelineOrientationTest.cpp` | 8 | 3 |
| `PipelineMetadataTest` | `PipelineMetadataTest.cpp` | 8 | 4, 6 |
| `PipelineLimitsTest` | `PipelineLimitsTest.cpp` | 13 | 7, 8, 9 |
| `PipelineEstimateTest` | `PipelineEstimateTest.cpp` | 9 | 10 |
| `PipelineFallbackTest` | `PipelineFallbackTest.cpp` | 14 | 12 |
| `PipelineCancelTest` | `PipelineCancelTest.cpp` | 9 | 13 |
| `PipelineErrorTest` | `PipelineErrorTest.cpp` | 13 | 14 |
| `PipelineLeakTest` | `PipelineLeakTest.cpp` | 6 | 14 |
| `PipelinePlanTest` | `PipelinePlanTest.cpp` | 5 | 2, 11, 14 |

Helpers: `PipelineSupport` (adapter), `PipelineFixtures` (sources, reference target size), `PipelineChecks` (container, quality,
upright and grid checks), `PipelineMatrix` (all-combinations driver), `PipelineHeicDamage` (`iloc` parser, strict libheif oracle).
`Main.cpp` gained an opt-in `TRANSCODE_TEST_TIMING=1` listener that prints per-case wall times.

## Rulings and interpretations encoded

- Binding decisions 1-6 as written. The pure fallback functions are only the *selections*; the when-to-fall-back rule (Corrupt on a
  Thumbnail/Preview selection) is inline in `runHeic`/`runNef`, so it is proven through real damaged files rather than a table.
- Output size is `targetSize` of the DECODED size. The long edge is asserted exactly; the short side may differ by one pixel for DCT-scaled
  JPEG and NEF previews (`Want::slack`), as the developer documents. Sources whose decoded size equals the source (PNG, HEIC, full) are exact.
- NEF pixel cap compares the visible raw size (3039x2014 = 6,120,546) on every path, as in the step 4 ruling.
- The HEIC thumbnail-over-cap case (thumbnail has more pixels than the cap, primary fits) exposes libheif refusing the whole file when
  its `max_image_size_pixels` is below any item; the result must be TooLarge, not a silent retry on the primary.
- `PipelineCancelTest::testThereIsAPollAfterTheLastRowBeforeTheEncode` pins a lower bound measured on the implementation (PNG: rows + 3
  polls) because the poll before the encode cannot be observed any other way.

## Progress Log

- **2026-12-03**: Suite written from the spec and decisions against a test-side adapter; compiled against the developer's headers with `-fsyntax-only`.
- **2026-12-03**: First run after the build handover: 650/657 (101 new cases). Failures were test-side: libjpeg itself rejects dimensions above
  65500 (SOF patch 65535 -> 65500), and DCT-scaled JPEG resizes from the scaled size so the short side is off by one (added `slack`).
  Then green. Trimmed fixtures to keep the new cases at about 45 s.
- **2026-12-03**: Added `PipelinePlanTest` (non-image sources, `decodeMemoryLimit`, `presetLongEdge`, forced NEF raw paths), a poll-count test and a
  TooLarge-thumbnail test after the mutation check showed gaps; one expectation relaxed (LibRaw half-size is 1519 or 1520 wide).
- **2026-12-03**: Mutation check (see below). Final: `transcode_tests` 658 cases green, clang warning-clean.

## Mutation check

18 mutants of `Pipeline.cpp` applied by the developer in three rounds (a mutant that fails the first assertion of nearly every thumb test, #13,
masks the others, hence the rounds), each restored from a backup afterwards.

| # | Mutation | Caught by |
|---|----------|-----------|
| 1 | orientation not applied | 4 orientation tests (JPEG/PNG EXIF, gray) |
| 2 | resize target computed from the oriented size | `PipelineOrientationTest` (JPEG, PNG, gray, large) dimension checks |
| 3 | fallback also on TooLarge | `PipelineFallbackTest::testThumbnailOverThePixelCapIsTooLargeAndNeverFallsBack` |
| 4 | fallback also on OpenFailed | NOT caught: equivalent mutant (the retry reopens the same missing file and fails identically) |
| 5 | `fellBack` never set | `PipelineFallbackTest` (HEIC, NEF), `PipelineLeakTest` fallback loops |
| 6 | pixel cap `>=` | the 4 `testPixelCapBoundary*` tests |
| 7 | 32-bit pixel product | `testPixelProductDoesNotWrapAt32Bits` |
| 8 | budget check `>=` | `testMemoryBudgetBoundaryIsTheEstimate` |
| 9 | budget check removed from the plan | tiny-budget, boundary and "before decoding" tests |
| 10 | ICC dropped | `PipelineMetadataTest` ICC tests |
| 11 | `iccDropped` not propagated | `testProfileRejectedByPngIsDroppedAndReported` |
| 12 | `wideGamutUntagged` not propagated | `testHeicWideGamutWithoutProfileIsFlagged` |
| 13 | thumb encoded with the preview preset | nearly every thumb -> jpeg check (mode, quant table) |
| 14 | poll before the encode removed | `testThereIsAPollAfterTheLastRowBeforeTheEncode` (polls 26, at least 27 required; a first, weaker count assertion missed it and was tightened) |
| 15 | poll at the start of `runRendition` removed | NOT caught: equivalent (the check is sticky, a decoder's first poll cancels at once, one poll in total) |
| 16 | preview edge 2000 | `testPresetLongEdges`, preview dimension checks |
| 17 | NEF fallback always HalfSize | selection table, damaged-NEF test |
| 18 | plan reports HeicPrimary for a thumbnail selection | planned == taken checks, fallback plan test |

## Known Gaps

- No real NEF with a flip other than 0 and none whose preview is unusable: "LibRaw applies the flip" and the preview-flip transform are proven only at the
  decoder level (step 4); the pipeline cannot be shown to orient a rotated NEF. NEF fallback is proven on a real file with damaged previews, and the
  raw paths via the forced-selection seam, not as the selected path of an undamaged file.
- `TooLarge`, `OpenFailed` and `Unsupported` on the HEIC thumbnail / NEF preview path are asserted only where a real file can provoke them
  (thumbnail over the pixel cap, vanished source); there is no exhaustive error x path table because the rule is inline.
- `OutOfMemory` and `PixelException` mapping (`InvalidArgument`) cannot be provoked without fault injection.
- Mutants 4 and 15 are equivalent as described above.
- HEIC irot/imir with HDR, 10-bit or alpha-with-orientation inputs and wide-gamut P3 thumbnails are not covered.
- Peak RSS / time / thread counts per path (TC-R01) are measured by the developer's tools, not asserted here (only the bomb test checks RSS growth).
