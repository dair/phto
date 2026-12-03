# Testing: Transcode JPEG/PNG Codecs (plan 0023 step 3)

**Plan Reference**: `docs/plan/0023.TRANSCODING.md` §3, §4.1 (JPEG/PNG rows), §4.3, §4.4, §4.5, §8.1, §8.2, §12 step 3;
`docs/plan/0027.TRANSCODING_TESTING.md` §3 (fixtures, independent checks) and TC-U03
**Status**: complete
**Coverage**: 14/14 acceptance criteria covered (100%)
**CTest suite**: `transcode_tests` (`ctest --preset default -R transcode_tests`)

Written from the spec and the team lead's binding decisions, not from the implementation. `CodecSupport.h/.cpp` is the
only test file that includes the codec `<transcode/...>` headers (`JpegCodec.h`, `PngCodec.h`). Fixtures are built, and
outputs checked, with **libjpeg/libpng called directly** (`RawJpeg`, `RawPng`), never with the production codecs
(0027 §3 independence rule). The committed `validations/{jpeg,png}/test/testimg.*` are used as extra inputs.

## Acceptance Criteria

| # | Criterion |
|---|-----------|
| 1 | JPEG DCT scale = SMALLEST `scale_num/8` whose libjpeg output is >= the destination in BOTH dimensions; scale and scaled size exposed (decision 1) |
| 2 | JPEG decode correctness: sampled pixels vs source (lossy tolerance) and vs raw libjpeg; gray stays 1 channel; progressive == baseline pixels; CMYK/YCCK -> RGB, Adobe-inverted CMYK handled (decision 2) |
| 3 | PNG decode: streaming and Adam7, all colour types, bit depths 1/2/4/8/16; 16-bit scaled with rounding; palette -> RGB(A with tRNS); sub-8-bit gray -> 8-bit; gray+alpha, gray+tRNS (and RGB+tRNS) -> RGBA; Adam7 == non-interlaced pixels (decision 3) |
| 4 | Probe: dimensions, layout, progressive/interlace, EXIF orientation 1-8 (both byte orders, JPEG APP1 / PNG eXIf), ICC (JPEG multi-chunk, PNG iCCP); reported, not applied (decision 4) |
| 5 | Probe is header only and allocates no pixel buffer; huge declared PNG/JPEG dimensions probe fine (decision 9) |
| 6 | JPEG encoder presets: thumb q80 baseline optimized Huffman, preview q85 progressive, full q90 baseline, all 4:2:0; gray -> 1 component; RGBA composited on white (decision 5) |
| 7 | JPEG output carries only JFIF APP0 + ICC APP2 (no EXIF/GPS/XMP/IPTC/COM/Adobe), ICC byte-equal incl. multi-chunk > 64 KiB (decision 5) |
| 8 | PNG encoder: 8-bit, non-interlaced, layout preserved, exact pixels incl. hidden colour under alpha 0, ICC in iCCP byte-equal, only IHDR/IDAT/IEND/iCCP chunks (decision 6) |
| 9 | Rejected ICC is dropped, output still produced, `iccDropped` reported (JPEG > 255 chunks; PNG invalid/mismatched header) (decision 7) |
| 10 | Truncated/corrupt/garbage/missing inputs give a typed `CodecException` (never `bad_alloc`), several cut points, header and body (decision 8) |
| 11 | Failure and cancel paths leak nothing: 300-iteration loops compare heap (`mallinfo2`) and open-fd counts (decision 8) |
| 12 | Cancellation through the resampler's cancel check stops the decode partway, is `Cancelled` not an error, decoder reusable afterwards (decision 8) |
| 13 | Memory estimates: monotonic in source and destination size, progressive JPEG > baseline, Adam7 PNG > streaming, spec orders of magnitude, saturation instead of wrap-around (§8.1) |
| 14 | Mis-sized `Resampler` sink / missing file are typed `InvalidArgument` / `OpenFailed` (PngCodec.h / JpegCodec.h contract) |

## Test Inventory

| Fixture | File | Cases | Criteria |
|---------|------|-------|----------|
| `JpegScaleTest` | `JpegScaleTest.cpp` | 9 | 1 (13 literal rows incl. exact 1/8 and 2/8 boundaries and the "short side alone forces a larger scale" case 4090x3000; reference vs `jpeg_calc_output_dimensions` on 15 sources x {512, 2048}; pure `chooseJpegScale` vs ceil-formula over a 14x5x7x5 grid; full-size = 8/8; gray/progressive) |
| `JpegDecodeTest` | `JpegDecodeTest.cpp` | 12 | 2 (4:4:4 and 4:2:0 vs source and raw libjpeg, progressive == baseline, quadrants through 2/8 scaling, scaled decode == resample of raw scaled decode, gray, Adobe CMYK, YCCK, plain CMYK, orientation not applied, committed fixture, determinism) |
| `JpegProbeTest` | `JpegProbeTest.cpp` | 14 | 4, 5 (layouts, progressive, CMYK/YCCK -> 3 ch, EXIF 1-8 x 2 byte orders, bad/absent orientation, first Exif APP1 wins, ICC 3 KB / 150 KB (3 chunks) / 100 KB in 7 KB chunks / reversed chunk order, gray ICC kept, CMYK ICC dropped, header-only file, 65000x65000, committed fixture) |
| `JpegEncodeTest` | `JpegEncodeTest.cpp` | 10 | 6 (quant tables exact per preset, mode, 4:2:0, optimized Huffman vs raw, size ordering, round-trip error, gray, RGBA on white, odd/degenerate sizes x 3 layouts x 3 presets, determinism, no rotation, JFIF) |
| `JpegMetadataTest` | `JpegMetadataTest.cpp` | 8 | 7, 9 (marker whitelist, ICC byte-equal at 65518/65519/65520/131038/131039 bytes, chunk numbering, > 64 KiB, probe->decode->encode strips EXIF/GPS/XMP/IPTC/COM, > 255 chunks dropped+reported) |
| `PngDecodeTest` | `PngDecodeTest.cpp` | 16 | 3 (every colour type x depth x {plain, Adam7} x 6 sizes incl. 1x1/1xN/Nx1, tRNS palette/gray/RGB, 16-bit rounding literals + libpng rule, Adam7 == plain, streamed and Adam7 downscale == reference resample, orientation reported, eXIf after IDAT, ICC in result, committed fixture) |
| `PngProbeTest` | `PngProbeTest.cpp` | 9 | 4, 5 (20 colour-type/depth/tRNS layouts, interlace flag, orientation 1-8 x 2 byte orders, bad orientation, ICC 132 B - 200 KB byte-equal, rejected iCCP -> empty, header-only cut at first IDAT, 60000x60000 plain and Adam7, committed fixture) |
| `PngEncodeTest` | `PngEncodeTest.cpp` | 9 | 8, 9 (layout + exact pixels for 1/3/4 ch, 8-bit non-interlaced header, alpha exact, odd sizes, chunk whitelist, ICC byte-equal 132 B - 200 KB, pipeline strips tEXt/zTXt/iTXt/tIME/eXIf, 5 rejected ICC variants dropped+reported, determinism) |
| `CodecErrorTest` | `CodecErrorTest.cpp` | 12 | 10, 11, 14 (JPEG cuts 25/50/90/99 % baseline+progressive, scaled and full; header cuts; garbage/empty/PNG-as-JPEG; bad precision and bogus DHT; PNG cuts x plain/Adam7, flipped IDAT byte, IHDR CRC, signature, JPEG-as-PNG; missing file; wrong sink; four leak loops) |
| `CodecCancelTest` | `CodecCancelTest.cpp` | 8 | 11, 12 (6 sources: baseline/progressive/gray JPEG, plain/Adam7/16-bit-RGBA PNG; cancel at poll 40 and 1, scaled JPEG, cancel during progressive scans (poll 3) and during an Adam7 read, >= 1 poll per row, reuse after cancel, 300-iteration leak loop) |
| `CodecEstimateTest` | `CodecEstimateTest.cpp` | 8 | 13 |

115 new cases (352 in `transcode_tests`). Helpers: `RawJpeg` (writer with markers/ICC/CMYK/YCCK, marker scanner, ICC reassembly, reference decode, expected quant table),
`RawPng`/`RawPngSpec` (writer for all colour types/depths/interlace + tRNS/iCCP/eXIf/text chunks, expected-pixel calculator, chunk walker, dimension patcher,
chunk inserter, ICC profile builder), `CodecFixtures` (quadrant images, flat JPEG generator, heap/fd counters, committed fixtures).

## Rulings and interpretations encoded

- Decisions 1-9 of the team lead's brief are encoded as written (see the criteria).
- Truncated JPEG data must be an error (libjpeg only warns); the cut points are inside the header and at 25/50/90/99 % of the file. A file that is only missing its EOI / IEND is not tested (ambiguous).
- JPEG "rejected ICC": libjpeg accepts any bytes, so only a profile needing more than 255 APP2 chunks is tested; PNG rejection uses invalid headers (libpng checks).
- RGB PNG with a tRNS colour key becomes RGBA (stated in `PngCodec.h`; decision 3 does not list it).
- CMYK without an Adobe marker is read as ink amounts ((255-C)(255-K)/255); Adobe CMYK/YCCK as inverted (C*K/255).
- PNG orientation: probe reads `eXIf` before the image data, the decode result also an `eXIf` after it (both from `PngCodec.h`).
- A chunk-size split of 65519 profile bytes per APP2 is assumed only for the chunk-count assertions (3 chunks for 150000 bytes, 4 for 200000); byte equality is the contract.
- Estimate numbers pinned from the §8.1 table only (< 40 MiB baseline JPEG thumb at 24 MP, >= 3 B/px progressive, >= 4 B/px Adam7); step 5 calibrates the rest.

## Progress Log

- **2026-12-03**: Suite written from the spec while `t3-dev` was implementing; all new translation units passed `clang++ -fsyntax-only -Wall -Wextra -Wpedantic -Werror` against the headers.
- **2026-12-03**: First run against the implementation: 6 of 350 failed, all test-side. libpng's read side rejects ICC profiles shorter than 176 bytes or with an empty tag table ("iCCP: too short"), so `makeIccProfile` now builds a one-tag profile of >= 176 bytes; the estimate monotonicity test compared 16:9 with 4:3 thumbs and now uses a single 4:3 chain. No implementation bug found. Added the two `pollCancel` tests (progressive scans, Adam7 read). Green: 352 cases.
- **2026-12-03**: Mutation check (all seven applied at once to `JpegCodec.cpp`/`PngCodec.cpp`, then restored): 25 failures, every mutant caught by at least one test — (1) no white compositing: `testRgbaIsCompositedOnWhite`; (2) width-only scale check: 3 `JpegScaleTest` cases; (3) Adobe inversion ignored: `testAdobeCmykInvertedGivesRgb`, `testAdobeYcckGivesRgb`; (4) 16-bit truncation: 6 `PngDecodeTest` cases; (5) extra COM marker: 5 `JpegMetadataTest` cases; (6) warnings non-fatal: truncation, header-only and 2 leak tests; (7) missing `jpeg_destroy_decompress`: both leak loops (heap +16 MB / +13.8 MB).

## Known Gaps

- No HEIC/NEF decoding (step 4); no `Pipeline` composition (step 5); the "decode -> resize -> orient -> encode" chain is only exercised piecewise.
- Large real-world memory use (measured RSS) is step 5 (TC-R01); the leak checks use a 768 KiB heap-growth bound and fd counts, with ASan runs left to the team lead.
- No test for libjpeg progressive decode with `buffered_image` or arithmetic-coded JPEG (libjpeg-turbo build dependent).
- Truncation that only removes the EOI marker / PNG IEND and trailing garbage after EOI are not asserted.
- JPEG 12-bit precision, 16-bit-per-component PNG with `sBIT`, and `gAMA`/`cHRM` colour chunks are not covered.
