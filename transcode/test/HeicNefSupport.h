#pragma once

// Test-side adapter between the plan 0023 step 4 spec (HEIC/NEF probe, selection, estimate, decode) and the transcode
// library API. The HEIC/NEF tests talk to this header only; HeicNefSupport.cpp is the single place that includes the
// <transcode/...> HEIC/NEF headers. Fixtures and references use libheif/LibRaw directly (HeicFixtures, NefFixtures).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "CodecSupport.h"

namespace hn_test {

using codec_test::Bytes;
using codec_test::Failure;
using pixel_test::Img;

enum class Path {
  Unknown,
  HeicThumbnail,
  HeicPrimary,
  NefPreview,
  NefHalfSize,
  NefFull,
};

const char* pathName(Path p);

enum class Preset {
  Thumb,
  Preview,
  Full,
};

/// Preset long edge: 512 / 2048 / 0 (full takes the source size).
long presetEdge(Preset p);

struct Dim {
  long w = 0;
  long h = 0;

  bool operator==(const Dim& o) const {
    return w == o.w && h == o.h;
  }
};

// ---- HEIC ----------------------------------------------------------------------------------------------------------

/// Probe as the library reports it (sizes after transformations). Built by hand for the selection tables.
struct HeicProbeIn {
  Dim primary;
  std::vector<Dim> thumbs;
  bool alpha = false;
};

struct HeicSel {
  bool thumbnail = false; ///< false: the primary image
  int index = 0;

  bool operator==(const HeicSel& o) const {
    return thumbnail == o.thumbnail && (!thumbnail || index == o.index);
  }
};

HeicSel selectHeic(const HeicProbeIn& probe, long targetLongEdge);
Dim heicSourceSize(const HeicProbeIn& probe, HeicSel sel);
/// Size reported by the estimate function: bytes for decoding `sel` and resampling to `target`.
std::size_t estimateHeic(const HeicProbeIn& probe, HeicSel sel, Dim target);

struct HeicProbeOut {
  Failure failure;
  HeicProbeIn probe;
  Bytes icc;
  bool wideGamutUntagged = false;
};

HeicProbeOut probeHeic(const Bytes& file);
HeicProbeOut probeHeicPath(const std::string& path);

// ---- NEF -----------------------------------------------------------------------------------------------------------

struct NefPreviewIn {
  bool jpeg = true;
  Dim size; ///< as stored (not rotated by the flip)
};

struct NefProbeIn {
  Dim raw; ///< LibRaw output size with the flip applied
  int orientation = 1;
  std::vector<NefPreviewIn> previews;
};

enum class NefKind {
  Preview,
  HalfSize,
  Full,
};

struct NefSel {
  NefKind kind = NefKind::Full;
  int index = 0;
  int scaleNum = 8;

  bool operator==(const NefSel& o) const {
    return kind == o.kind && (kind != NefKind::Preview || (index == o.index && scaleNum == o.scaleNum));
  }
};

NefSel selectNef(const NefProbeIn& probe, Preset preset, long targetLongEdge);
/// LibRaw `sizes.flip` as the EXIF orientation value (1..8) the probe reports.
int orientationFromFlip(int flip);
/// Estimate for `sel` -> `target`.
std::size_t estimateNef(const NefProbeIn& probe, NefSel sel, Dim target);

struct NefProbeOut {
  Failure failure;
  NefProbeIn probe;
};

NefProbeOut probeNef(const Bytes& file);
NefProbeOut probeNefPath(const std::string& path);

// ---- decode --------------------------------------------------------------------------------------------------------

struct Limits {
  std::uint64_t maxPixels = 0;
  std::uint64_t maxMemoryBytes = 0;
};

struct DecodeOut {
  Failure failure;
  bool cancelled = false;
  Path path = Path::Unknown;
  Img image;            ///< All pushed rows at the decoded size (identity resampler); valid when !failed && !cancelled.
  Dim decoded;          ///< DecodeResult::size
  int sinkChannels = 0; ///< Channel count the sink factory was asked for (0 = never called).
  Dim sinkSize;         ///< Size the sink factory was asked for.
  int sinkCalls = 0;
  int scaleNum = 0;
  int orientation = 0;
  Bytes icc;
  bool wideGamutUntagged = false;
  long polls = 0;      ///< Cancel-check polls (decoder + sink rows).
  long rowsPushed = 0; ///< Rows that reached the sink before the decode ended.
};

/// cancelAtPoll > 0: the cancel check returns true from that (1-based) call on. 0 never cancels.
DecodeOut decodeHeic(const Bytes& file, HeicSel sel, const Limits& limits = {}, long cancelAtPoll = 0);
DecodeOut decodeNef(const Bytes& file, NefSel sel, const Limits& limits = {}, long cancelAtPoll = 0);
/// Same on a path that is not a temp file (missing file, directory, unreadable file).
DecodeOut decodeHeicPath(const std::string& path, HeicSel sel, const Limits& limits = {}, long cancelAtPoll = 0);
DecodeOut decodeNefPath(const std::string& path, NefSel sel, const Limits& limits = {}, long cancelAtPoll = 0);

} // namespace hn_test
