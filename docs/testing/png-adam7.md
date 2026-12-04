# Testing: Interlaced (Adam7) PNG validation

**Plan Reference**: none (integrity fix; found by the 0023 step 11 soak, which saw `IDAT: Too much image data` on Adam7 uploads)
**Status**: complete
**Coverage**: 5/5 acceptance criteria covered (100%); the `imagestore -n` dry run (criterion 5) is a manual check

## The bug

Both PNG ingest validators (`validations/png/validate_png.cpp`, blob; `imager/PngStreamValidatorImpl.cpp`, stream)
called `png_read_row` `height` times without `png_set_interlace_handling`. An Adam7 image is stored as 7 passes
with about 1.9x `height` rows in total, so only the first passes (all of 1-5, the start of 6) were decoded.
Damage in the late passes (6 and 7: 75% of the pixels) was never seen, and valid files made libpng warn
"IDAT: Too much image data". The fix reads `passes x height` rows.

## Criteria

| # | Criterion | Covered by |
|---|-----------|------------|
| 1 | Valid Adam7 PNGs of every colour type / bit depth / odd size pass both validators, with no libpng warning | `testValidInterlacedImagesAcceptedWithoutWarnings` (blob), `testValidInterlacedAcceptedByBothWithoutWarnings` (blob + stream) |
| 2 | Damage in the late passes (CRC-clean) is INVALID in both | `testDamageInAnyPassRejected`, `testDamageInAnyPassRejectedByBoth` |
| 3 | Blob and stream verdicts are identical on all Adam7 cases, valid and damaged | `testBlobAndStreamAgreeOnEveryInterlacedCase` (and the agreement check inside every run) |
| 4 | Non-interlaced behaviour unchanged | `testControlsNonInterlacedUnchanged` (both suites), existing `ValidatePngTest`, `StreamValidatorEquivalenceTest` |
| 5 | `imagestore -n` on `/tmp/soakx/p12a.png` prints no libpng warning | manual, see Progress Log |

## Test Inventory

| Test | File | Criteria | Status |
|------|------|----------|--------|
| `ValidatePngAdam7Test` (4 tests) | `validations/png/test/test_validate_png_adam7.cpp` (binary `test_validate_png`) | 1, 2, 4 (blob validator) | ✅ |
| `PngAdam7Test` (4 tests) | `imager/test/PngAdam7Test.cpp` (binary `png_adam7_tests`, ctest `PngAdam7Tests`, 0.3 s) | 1-4 (blob + stream) | ✅ |

Shared generator (test-only, no fixture files committed): `validations/png/test/Adam7Fixtures.{h,cpp}`
(geometry, libpng writer, hand-built PNG, IDAT rewrite with recomputed length and CRC),
`Adam7Cases.cpp` (the case lists), `StderrCapture.{h,cpp}` (dup2 redirect of fd 2; libpng prints to stderr).
Shared deliberately, against the usual "helpers are copied" convention, so that both suites run provably identical
inputs. `PngAdam7Tests` is its own binary rather than part of `StreamValidatorEquivalenceTest`, because
`ImagerTests` takes minutes and that file is already over 400 lines.

### Case lists

- **Valid (174)**: all 19 colour type / depth combinations (gray 1/2/4/8/16, gray+alpha 8/16, RGB 8/16, RGBA 8/16,
  palette 1/2/4/8 with and without tRNS) at 37x29, and at 1x1, 1x9, 9x1, 3x5, 5x3, 2x2, 4x4, 8x8 (empty passes),
  plus 130x70 RGB, 1x64 RGBA16, 64x1 gray1. Written by the libpng encoder (adaptive filters, real deflate).
  The warning check asserts stderr holds no `libpng warning` at all.
- **Corrupt (416)**, 12 image shapes (64x64 RGB8, 37x29 gray1, 33x17 gray16, 40x40 pal4+tRNS, 31x31 RGBA8,
  25x13 gray+alpha16, 7x7, 3x5, 8x8 gray2, 1x9, 9x1, 21x21 pal8), all with correct chunk CRCs:
  - raw domain (hand-built; the scanline stream is damaged before deflate, so the zlib stream is intact):
    cut at the start and in the middle of every non-empty pass, 1 byte short at the end, and an invalid filter byte
    (9) in the first and in the last row of every pass;
  - compressed domain (libpng-encoded): IDAT stream cut at 50%, 75%, 90% and end-16, length and CRC rewritten;
  - byte flips 5/12/30 bytes before the stream end: expectation `Either` (only blob == stream is asserted);
  - undamaged baselines of both encoders (`Valid`, no warnings), so every damage case has a proven-good twin.
- **Controls**: non-interlaced valid matrix (4 sizes) plus cuts and flips of the same 12 shapes.

## Mutation check (with png-dev)

| Mutant | `test_validate_png` | `PngAdam7Tests` |
|--------|---------------------|-----------------|
| a: no interlace handling, `height` rows (the original bug), both validators | caught: 135/174 valid cases fail (warning), 113/416 damage cases fail (only pass 6/7 and end-1 cases) | caught: same counts |
| b: `png_set_interlace_handling` called but only `height` rows read | caught: 155/174, 296/416 | caught: same counts |
| c: fix in the blob validator only | not caught (blob suite only sees the blob validator; correct) | caught: 3 of 4 tests fail (135/174 valid, 141/416 damage cases show blob/stream disagreement) |
| d: fix in the stream validator only | caught: 135/174, 113/416 | caught: 3 of 4 tests fail |

Non-interlaced controls stayed green in every mutant. The damage cases that fail on the unfixed code are exactly the
late-pass ones, as designed.

## Findings

- libpng 1.6.56 treats a filter byte above 4 as an error (`bad adaptive filter value`): `badfilter` cases are `Invalid`.
- All byte flips near the end of the deflate stream were rejected by the fixed validators (zlib data check).
  They stay `Either` because that depends on zlib and libpng, not on this fix.
- 1x1 and similar images never printed the warning even before the fix (nothing left unread); the 37x29 and 1x9 ones did.
- libpng warnings are not fatal in either validator (unchanged policy); ancillary-chunk damage is out of scope here.

## Progress Log

- **2026-12-04**: Fixtures, `ValidatePngAdam7Test` (4) and `PngAdam7Test` (4) added. Green on the fix, red under
  mutants a-d as above. Final run on the fixed code: `test_validate_png` (10 cases), `PngAdam7Tests` (4), the other
  validator suites, `ImagerTests` (51 s, includes the existing interlaced cases of `StreamValidatorEquivalenceTest`) all pass.
- **2026-12-04 (manual, criterion 5)**: `imagestore -n -c <cfg> < list` over `/tmp/soakx/p12a.png` (16.9 MB Adam7),
  `p3at.png` (Adam7) and `p3.png` (non-interlaced): 3 processed, 3 valid, 0 errors, nothing but the status lines on
  stderr (no libpng warning).

## Known Gaps

- Trailing extra image data after the last row (libpng benign warning "Too much image data" on a *valid-structure* file)
  is not asserted either way.
- Adam7 + tRNS for gray/RGB, `PLTE` with fewer than 2^depth entries and `sBIT`/`gAMA`-style ancillary chunks are not generated.
- Large (> 8 MB) interlaced PNGs: covered by the existing `StreamValidatorEquivalenceTest` (`il_large`), not by this suite.
