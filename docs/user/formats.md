# Supported Formats

Imager validates every file before storing it. Validation is format-specific — it goes beyond checking the file extension and actually decodes or parses the file content to verify integrity. This document describes what each validator does, what extensions it recognizes, and known limitations.

## Format Summary

| Format | Extension(s) | Validation Library | Notes |
|--------|--------------|--------------------|-------|
| JPEG | `.jpg`, `.jpeg` | system libjpeg | Full decode |
| PNG | `.png` | system libpng | Full decode |
| HEIC/HEIF | `.heic`, `.heif` | system libheif | Container decode |
| Nikon NEF | `.nef` | system LibRaw | Raw decode |
| MOV/MP4 | `.mov`, `.mp4` | system libavformat + libavcodec | Container demux + trial decode |
| Apple AAE | `.aae` | Pure C++ (no external dep) | XML/plist structure scan |

All extension matching is case-insensitive. `.JPG`, `.Jpg`, and `.jpg` are all recognized.

What `imagerd` serves for each format when a client asks for a thumbnail, preview or conversion is described in [Renditions](#renditions).

---

## JPEG

**Extensions:** `.jpg`, `.jpeg`

**Validation library:** system libjpeg (libjpeg-turbo or standard libjpeg)

**What validation checks:**

- The file begins with the JPEG SOI marker (`0xFF 0xD8`)
- The file can be fully decoded by libjpeg without errors
- libjpeg's error reporting is used to catch corrupt, truncated, or malformed files

**Accepted files:**

- Standard JPEG (JFIF)
- EXIF JPEG (the common format from digital cameras)
- Progressive JPEG
- JPEG files with embedded ICC color profiles
- JPEG files with IPTC metadata

**Rejected files:**

- Files whose content is not JPEG even if the extension is `.jpg`
- Truncated JPEGs (incomplete scan data)
- JPEGs with corrupt Huffman tables or invalid quantization tables
- Files under the minimum size to contain any valid JPEG structure

**Known limitation:** JPEG validation decodes the full image into memory. For very large JPEGs (>100 MB), this can be slow and memory-intensive.

---

## PNG

**Extensions:** `.png`

**Validation library:** system libpng

**What validation checks:**

- The file begins with the PNG signature bytes (`\x89PNG\r\n\x1a\n`)
- The IHDR chunk is present and valid
- The file can be fully decoded by libpng
- CRC checksums on all chunks are verified by libpng

**Accepted files:**

- All bit depths (1, 2, 4, 8, 16)
- All color types (grayscale, RGB, RGBA, indexed, grayscale-alpha)
- Interlaced (Adam7) and non-interlaced PNGs
- PNGs with optional metadata chunks (tEXt, iTXt, pHYs, etc.)

**Rejected files:**

- Files whose content is not PNG even if the extension is `.png`
- PNGs with corrupt chunk data or failing CRC checks
- Truncated PNGs (incomplete IDAT data)

---

## HEIC/HEIF

**Extensions:** `.heic`, `.heif`

**Validation library:** system libheif

**What validation checks:**

- The file is a valid HEIF container (ISO Base Media File Format)
- The container can be decoded by libheif without errors (strict decoding: truncated files are rejected, not just warned about)
- At least one image item is present in the container

**Accepted files:**

- HEIC files from iOS/macOS devices
- HEIF files with HEVC, AV1 (AVIF), or other supported codecs
- Multi-image HEIF containers (burst photos, image sequences)
- HEIC files with embedded depth maps or auxiliary images

**Rejected files:**

- Files that are not valid HEIF containers
- Files where libheif reports a decode error, including truncated files
- Containers with no image items

**Notes:**

- **Residual risk:** strict decoding was verified on one 12 MP fixture and generated plain, alpha, 10-bit and grid HEICs. It is not verified on multi-image files, HDR (NCLX/PQ) files or other real camera/iPhone files. If a valid HEIC is rejected as `BrokenFile`, suspect strict decoding first.
- HEIF is a container format. Imager validates that the container is well-formed and decodable, not that a specific codec is present.
- `.avif` files (AVIF images) technically use the same HEIF container. They are not listed as a recognized extension, but if passed with a `.heic` or `.heif` extension they will be validated successfully.

---

## Nikon NEF

**Extensions:** `.nef`

**Validation library:** system LibRaw

**What validation checks:**

- The file is a valid RAW container (TIFF-based) readable by LibRaw
- LibRaw can successfully unpack the RAW data
- The file contains at least one valid image component

**Accepted files:**

- Nikon NEF files from any Nikon camera model supported by LibRaw
- Compressed and uncompressed NEF variants

**Rejected files:**

- Files that are not valid RAW containers
- NEF files from camera models not yet supported by the installed LibRaw version
- Truncated or corrupt NEF data

**Notes:**

- LibRaw is updated separately from Imager. If a newer Nikon camera produces NEF files that the installed LibRaw version does not recognize, those files will be rejected as unsupported. Upgrading the system LibRaw package resolves this.
- Only `.nef` is recognized. Canon CR2/CR3, Sony ARW, and other RAW formats are not currently validated (they are rejected as `UnsupportedFormat`).

---

## MOV / MP4

**Extensions:** `.mov`, `.mp4`

**Validation libraries:** system libavformat + libavcodec

**What validation checks:**

- libavformat can open and demux the container (QuickTime/ISOBMFF)
- At least one video or audio stream is present in the container
- libavcodec can perform a trial decode of at least the first frame

The trial decode is a deeper check than container validation alone: it catches files that have a valid container wrapper but corrupt codec data inside.

**Accepted files:**

- MOV files from iOS/macOS devices, GoPro, DJI, and other QuickTime sources
- MP4 files from any source (H.264, H.265/HEVC, AV1, etc.)
- Files with audio-only tracks in a QuickTime container
- Files with multiple video streams

**Rejected files:**

- Files that are not valid QuickTime or ISOBMFF containers
- Containers with no decodable streams
- Files where the first frame of video cannot be decoded by libavcodec

**Notes:**

- Trial decode uses the first video packet in the file. Files with a valid container header but completely corrupt video data (e.g., the first keyframe is missing) will be rejected.
- Very large video files are not read in full during validation — only the container headers and first packet are examined.
- The validation can be slow if a large video file needs a long seek to find the first video packet.

---

## Apple AAE

**Extensions:** `.aae`

**Validation library:** Pure C++ (no external dependency)

**What validation checks:**

- Minimum size of 64 bytes
- Presence of `<?xml` near the start of the file
- Presence of `<plist` within the first 512 bytes
- XML/plist well-formedness (lightweight structural scan)
- Presence of at least one `<dict>` root element with at least one key

**Accepted files:**

- Standard AAE files produced by Apple Photos on iOS and macOS
- Any well-formed XML Apple plist file with a `<dict>` root

**Rejected files:**

- Non-XML data (e.g., binary plists, JPEG headers)
- Files that are too small to contain valid XML
- XML files that are not Apple plist format
- Malformed XML that cannot be parsed

**Notes on sidecar behavior:**

AAE files are not independent media. They are sidecar files that carry non-destructive edit metadata for a parent image. Their storage filename is `<parentHash>_<aaeHash>.aae`: the parent image's SHA256 hash plus their own, so several different AAEs for one photo are all kept. See [Storage and Data Model: AAE Sidecars](storage.md#aae-sidecars) for a full explanation of how pairing, orphan handling, and cascade deletion work.

---

## Renditions

Validation decides what is stored. **Renditions** decide what `imagerd` returns from `GET /items/{id}/content` when a client asks for a size or format (`?size=thumb|preview|full`, `?format=`, or an `Accept` header). The stored original is never changed; a rendition is a JPEG or PNG derived from it and cached on disk. Renditions need `[transcode] enabled = true` ([Deployment](DEPLOYMENT.md#transcode-rendition-cache)); without it, originals are still served and a request that needs a rendition answers `406`. Parameters, statuses and headers are in the [REST API reference](API.md#get-itemsidcontent); the design is [plan 0023](../plan/0023.TRANSCODING.md).

A request with neither `size` nor `format` always returns the original, so existing download clients are unaffected.

### What each size produces

| Preset | Long edge | JPEG output | Use |
|--------|-----------|-------------|-----|
| `thumb` | 512 px | quality 80, 4:2:0, baseline | grids |
| `preview` | 2048 px | quality 85, 4:2:0, progressive | detail view |
| `full` | source size | quality 90, 4:2:0, baseline | only when the client cannot display the original |

A source smaller than the preset edge is re-encoded at its own size; renditions are never upscaled. JPEG and PNG sources keep their format (a PNG rendition keeps alpha, an RGBA PNG rendered to JPEG is composited on white); HEIC and NEF produce JPEG. `?format=` or `Accept` can switch a rendition to the other of JPEG and PNG.

### Per source format

| Source | `thumb` / `preview` decode path | `full` rendition | Orientation | Colour |
|--------|---------------------------------|------------------|-------------|--------|
| JPEG | libjpeg DCT scaling: the smallest 1/8..8/8 reduction whose output is still at least the target, so a 24 MP thumb decodes at 1/8 | Only when the client refuses JPEG and accepts PNG; otherwise the original is served | EXIF orientation (first APP1 segment) applied after resizing | ICC profile passed through; CMYK/YCCK converted naively to RGB and the profile dropped |
| PNG | Row-by-row decode streamed into the resizer; 16-bit reduced to 8-bit, palette and gray expanded; Adam7 files need the whole image in memory | Only when the client refuses PNG; then JPEG | `eXIf` chunk orientation applied | `iCCP` profile passed through |
| HEIC / HEIF | The smallest embedded thumbnail that is at least the target size and has the same aspect (within 1 %); iPhone thumbnails are a few hundred pixels, so a 512 px thumb usually decodes the primary image | Primary image decoded, JPEG; the original is served instead when `Accept` lists `image/heic` or `image/heif` explicitly | libheif applies `irot`/`imir`; the EXIF orientation inside the file is ignored, so photos do not rotate twice | ICC profile passed through (Display P3 from iPhones). `nclx`-only P3 or BT.2020 files are treated as sRGB (slightly desaturated) and counted in `phto_transcode_untagged_wide_gamut_total`. HDR is reduced to 8-bit |
| NEF | The smallest embedded JPEG preview that is at least the target size and has the same aspect (within 1 %), decoded like any JPEG. Without one, LibRaw `half_size` (no demosaic) when half the raw long edge is large enough, else a full demosaic | An embedded preview only if it is at least 90 % of the raw size in both dimensions (common on recent Nikon bodies); else full LibRaw demosaic, the most expensive path. The raw file is served only with `format=original` | LibRaw applies the file orientation on the raw paths; the flip of an embedded preview is applied by the pipeline | LibRaw output is sRGB. Previews are treated as sRGB, so an Adobe RGB camera setting renders slightly desaturated |
| MOV, MP4 | None: no video renditions in v1 | `size=full` with `format=auto` or `original` returns the stored file; `format=jpeg|png` is `415` | n/a | n/a |
| AAE | None | Same as video: the stored file (`application/xml`) | n/a | n/a |

`thumb` or `preview` of a MOV, MP4 or AAE item is `415 UnsupportedFormat`. Video poster frames and video transcoding are a later stage ([plan 0023 section 13](../plan/0023.TRANSCODING.md)).

### What a rendition contains

- **No metadata.** EXIF (GPS, serial numbers, maker notes), XMP, IPTC and comments are not copied. Only the ICC profile (and libjpeg's JFIF header) are written. The original keeps everything and is served byte-identical to any authenticated user, GPS included.
- **Orientation baked in.** The pixels are rotated after resizing, so every client shows the image upright whether or not it understands EXIF.
- **Colour.** Profiles are passed through, not converted: Chrome, Firefox, Safari and iOS manage tagged JPEG and PNG, and Android does from API 26 in `ImageDecoder` and in Coil/Glide. A client that ignores ICC shows a Display P3 photo slightly desaturated. There is no `lcms2` conversion in v1.
- **Preferred embedded previews.** A NEF preview is rendered with the camera's picture control and white balance, so it can differ from LibRaw's neutral rendering of the raw data. It is preferred whenever it is large enough.

### Limits and failures

A source over `max_source_megapixels` (default 100), or a decode whose estimated memory exceeds `max_memory_mb`, is `413 TooLarge`. A file that decodes badly, which ingest does not always catch (for example a damaged embedded NEF preview or HEIC thumbnail), falls back to the primary decode path once; if that also fails the request is `500`. Failures and `413` are remembered for 10 minutes so a bad file is not decoded again on every request. Memory per path is measured in [Deployment: Rendition memory](DEPLOYMENT.md#rendition-memory).

---

## Adding a File with an Unknown Extension

If you pass a file with an extension that is not in the table above, Imager returns `UnsupportedFormat` without reading the file content.

**Common scenarios:**

- `.cr2`, `.cr3` (Canon RAW) — rejected; LibRaw support planned but not yet implemented
- `.arw` (Sony RAW) — rejected
- `.dng` (Adobe DNG) — rejected
- `.gif`, `.bmp`, `.tiff` — rejected
- `.raf`, `.rw2`, `.orf` — rejected
- `.m4v`, `.ts`, `.mkv` — rejected
- Files with no extension — rejected

To add support for a new format, a validator implementing `validation::IValidator` must be created and registered in `imager::Validators.h`.

---

## Validation Error Codes

| Scenario | `ErrorCode` returned |
|----------|----------------------|
| File is corrupt or malformed | `BrokenFile` |
| Extension is not recognized | `UnsupportedFormat` |
| File is already in the library | `DuplicateFile` |
| Format-specific library not installed | Build failure (at compile time, not runtime) |

`BrokenFile` and `UnsupportedFormat` are distinct codes because the appropriate response is different: a broken file should be flagged for inspection, while an unsupported extension is usually just filtered out of the import.
