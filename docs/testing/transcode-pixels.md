# Testing: Transcode Pixel Primitives (plan 0023 step 2)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §4.2, §4.4, §8.2, §11 (unit-test row), §12 step 2
**Status**: complete
**Coverage**: 12/12 acceptance criteria covered (100%)
**CTest suite**: `transcode_tests` (same executable as the negotiation core; `ctest --preset default -R transcode_tests`)

Written from the spec and the team-lead's decisions/rulings, not from the implementation. `PixelSupport.h/.cpp` is the
only file that includes the pixel `<transcode/...>` headers (`Image`, `Resampler`, `Geometry`, `Orient`, `Exif`);
tests use the plain `Img` struct and `Status` enum. `PixelFixtures` (image generators) and `TiffFixtures`
(hand-built TIFF/EXIF byte streams) are shared helpers.

## Acceptance Criteria

| # | Criterion |
|---|-----------|
| 1 | `targetSize`: no upscale, long side exactly L, short side `max(1, round(...))` with ties half up, portrait/landscape, extreme aspect, zero argument → `{0,0}` |
| 2 | Resampler output dimensions equal `targetSize` for many (src, L) pairs incl. primes, 1×N, N×1, k = 1 and large k; channels preserved |
| 3 | dst == src: output byte-identical to input (including alpha-0 colour: plain copy) |
| 4 | Flat field exact for 1/3/4 channels and values 0/1/127/255 |
| 5 | Gradients stay monotonic and near-linear; mirrored input gives mirrored output; fine checkerboards approach mid-grey; step edges clamp rather than wrap |
| 6 | Premultiplied alpha: no colour bleed from transparent pixels; fully transparent input gives all-zero output; transparent output pixels have RGB 0 |
| 7 | Streaming push vs whole-image wrapper byte-identical for every granularity; resampler does not retain caller row pointers |
| 8 | Row-count errors (too few / too many / none) reported as errors |
| 9 | Invalid input reported as an error: zero/negative dims, unsupported channel counts, w×h×ch overflow, `longEdge` ≤ 0 |
| 10 | Cancellation: polled at least once per row, reported as `Cancelled` (not `Error`), unset flag never cancels |
| 11 | Orientation: 8 transforms with exact positions on an asymmetric 2×3, dimension swap for 5–8, compositions, out-of-range value = identity |
| 12 | EXIF: both byte orders, values 1–8, IFD0 only, SHORT/count 1 only, bounds-checked, 64 KiB truncation, APP1 helper, never throws |

## Test Inventory

| Fixture | File | Cases | Criteria |
|---------|------|-------|----------|
| `TargetSizeTest` | `TargetSizeTest.cpp` | 11 | 1 (explicit tables, ties up vs banker's, near-ties, 1-px short sides, 100000×1, 2e9-sized sources, 40×40×45 sweep against an independent integer reference, invariants, zero args) |
| `ResamplerSizeTest` | `ResamplerSizeTest.cpp` | 8 | 2, 3 (exact size for ~80 pairs × channels, primes, degenerate axes, k from 1 to 100, no-upscale identity) |
| `ResamplerQualityTest` | `ResamplerQualityTest.cpp` | 12 | 4, 5 (flat, per-channel flat, H/V ramps ±3 of ideal and monotonic, RGB ramp, mirror ±1 on block-aligned sizes and mean-bounded for partial blocks, 1/2/4-px checkerboards in [124,131], 3/5/7-px bounded, step edge) |
| `ResamplerAlphaTest` | `ResamplerAlphaTest.cpp` | 9 | 3, 6 (green-under-transparent, blue-under-transparent/white, all-zero output, loud RGB under alpha 0, random colour with alpha-0 invariant, transparent/white checkerboard, translucent flat field, opaque RGBA vs RGB, same-size copy keeps colour under alpha 0) |
| `ResamplerStreamingTest` | `ResamplerStreamingTest.cpp` | 8 | 7 (noise × 1/3/4 channels × k=1/large/partial blocks, thin and 1×1 images, pass-through, primes, repeat runs; 8 chunk patterns each) |
| `ResamplerErrorTest` | `ResamplerErrorTest.cpp` | 14 | 8, 9, 10 |
| `OrientationTest` | `OrientationTest.cpp` | 12 | 11 (literal 2×3 expectations, reference-mapping check on 7 sizes × 3 channel counts, compositions, 6×4 = identity, degenerate shapes, out-of-range = identity) |
| `ExifTest` | `ExifTest.cpp` | 12 | 12 (valid input) |
| `ExifMalformedTest` | `ExifMalformedTest.cpp` | 13 | 12 (malformed input; every-truncation, every-single-byte-mutation and 4000 pseudo-random buffers) |

99 new cases (plus the developer's `PixelSanityTest`); `transcode_tests` runs 230+ cases in ~3 s.

## Rulings and interpretations encoded

- Orientation value outside 1..8 → identity (ruling 2026-12-03).
- Cancellation: only "≥ 1 poll per row", `Cancelled` ≠ `Error`; exact poll counts are not asserted.
- EXIF: entry count running past the buffer → 1; type must be SHORT with count 1 (LONG 6 → 1); input > 64 KiB is *truncated* to 65536 bytes (valid TIFF padded past the cap still reads; an IFD or entry table crossing/after byte 65536 → 1).
- `longEdge == 0` or negative: `targetSize` returns `{0,0}`; the resampler (via zero dst) reports `Error`.
- dst == src is a byte copy (alpha-0 colour kept); the "RGB = 0 at alpha 0" rule applies only to filtered output.
- Flat translucent RGBA: alpha exact, colour ±1; opaque RGBA/gray/RGB exact.
- Rows of a horizontal ramp (and columns of a vertical one) may differ by 1 level (float rounding at a .5 tie): first run found 82 vs 83; the test allows ±1.

## Progress Log

- **2026-12-03**: Suite written from the spec while the implementation was in progress; first build compiled clean. First run: 228/230, the two failures being over-strict assumptions in the test (identical rows of a ramp) and relaxed to ±1; all green afterwards.

## Known Gaps

- The API only has single-row `pushRow`; "push granularity" cases stage N rows in a scratch buffer and poison each row after its push (checks that the resampler copies the data). True multi-row pushes do not exist to test.
- No JPEG/PNG/HEIC/NEF decoding (steps 3–4); EXIF is tested on raw TIFF and APP1 payloads only.
- Unsupported dimension ranges (> `uint32_t`) cannot be expressed through the API; the adapter reports them as `Error` itself, so overflow is exercised only up to 2³²−1 per axis.
- Linear-light filtering is out of scope (§4.2 filters gamma-encoded values); no test pins the gamma darkening.
- Allocation-failure (`AllocationFailed`) is not exercised: no portable way to provoke it without huge allocations.
- `ExifMalformedTest.cpp` is 309 lines (slightly above the ~300 guideline).
