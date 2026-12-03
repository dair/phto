#pragma once

// Test-side adapter between the plan 0023 step 5 spec (rendition Pipeline: planRendition / runRendition, fallback
// choice, estimate) and the transcode library API. The pipeline tests talk to this header only; PipelineSupport.cpp is
// the single place that includes the <transcode/Pipeline...> headers. Fixtures and output checks use libjpeg/libpng/
// libheif/LibRaw directly (RawJpeg, RawPng, HeicFixtures, NefFixtures).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "CodecSupport.h"

namespace pipe_test {

using codec_test::Bytes;
using codec_test::Failure;
using pixel_test::Img;

enum class Fmt {
  Jpeg,
  Png,
};

enum class Pst {
  Thumb,
  Preview,
  Full,
};

enum class Src {
  Jpeg,
  Png,
  Heic,
  Nef,
};

const char* fmtName(Fmt f);
const char* pstName(Pst p);
const char* srcName(Src s);

/// Preset long edge: 512 / 2048 / 0 (full takes the decoded size).
long presetEdge(Pst p);

/// PipelineLimits with the binding defaults (decision 1): 100 MP and 1 GiB.
struct Limits {
  std::uint64_t maxSourcePixels = 100'000'000ULL;
  std::uint64_t maxMemoryBytes = 1ULL << 30;
};

/// The library's own default-constructed limits (decision 1: 100 MP, 1 GiB), for the defaults test.
Limits libraryDefaultLimits();

enum class Path {
  Unknown,
  JpegScaled,
  Png,
  HeicThumbnail,
  HeicPrimary,
  NefPreview,
  NefHalfSize,
  NefFull,
};

const char* pathName(Path p);

/// Result of planRendition (everything decided from the headers).
struct PlanOut {
  Failure failure;
  std::size_t estimate = 0;  ///< plan.estimateBytes
  Path path = Path::Unknown; ///< decode path the selection leads to
  long sourceW = 0;          ///< header size of the whole source
  long sourceH = 0;
  std::uint64_t sourcePixels = 0;
};

/// Reads the headers of `path` only.
PlanOut plan(const std::string& path, Src src, Pst preset, Fmt fmt, const Limits& limits = {});

/// Everything runRendition reports plus where a failure happened.
struct RunOut {
  Failure planFailure;              ///< planRendition threw
  Path plannedPath = Path::Unknown; ///< decode path the plan selected
  Failure runFailure;               ///< runRendition threw
  bool cancelled = false;
  Bytes bytes;
  Fmt format = Fmt::Jpeg;
  long w = 0;
  long h = 0;
  Path path = Path::Unknown;
  bool iccDropped = false;
  bool wideGamutUntagged = false;
  bool fellBack = false;
  long polls = 0; ///< how often the cancel check was polled

  bool failed() const {
    return planFailure.failed || runFailure.failed;
  }

  const Failure& failure() const {
    return planFailure.failed ? planFailure : runFailure;
  }

  bool ok() const {
    return !failed() && !cancelled;
  }
};

/// plan + run on the file at `path`. `cancelAtPoll` > 0 makes the cancel check return true from that (1-based) call
/// on; 0 never cancels (polls are still counted).
RunOut render(const std::string& path, Src src, Pst preset, Fmt fmt, const Limits& limits = {}, long cancelAtPoll = 0);

/// Same for bytes (written to a unique temp file for the duration of the call).
RunOut renderBytes(const Bytes& file, Src src, Pst preset, Fmt fmt, const Limits& limits = {}, long cancelAtPoll = 0);

/// Plans once, then runs the plan with a cancel check that is already true at the first poll.
RunOut renderCancelledImmediately(const std::string& path, Src src, Pst preset, Fmt fmt);

/// Plans, then deletes the source file, then runs the plan (the source "vanished" between the two phases).
RunOut renderRemovingSourceAfterPlan(const std::string& path, Src src, Pst preset, Fmt fmt);

/// planRendition for a source kind the pipeline has no decoder for (0 Mov, 1 Mp4, 2 Aae, 3 Unknown).
Failure planNonImage(int kind, const std::string& path);

/// Like render() on a NEF with the selection forced to LibRaw half-size (`half`) or full demosaic (measurement seam).
RunOut renderNefForced(const std::string& path, Pst preset, Fmt fmt, bool half);

/// decodeMemoryLimit(estimate, limits) and presetLongEdge(preset, decodedW x decodedH).
std::uint64_t decodeMemoryLimitOf(std::uint64_t estimate, const Limits& limits);
std::uint32_t presetLongEdgeOf(Pst preset, std::uint32_t decodedW, std::uint32_t decodedH);

// ---- fallback selections (decision 5) -------------------------------------------------------------------------------

/// The pure selection after a Corrupt HEIC thumbnail: the path it leads to (HeicPrimary).
Path heicFallbackPath();

/// The pure selection after a Corrupt NEF preview for a raw output of rawW x rawH: HalfSize when
/// floor(rawLong / 2) >= targetLongEdge for Thumb/Preview, else Full (always Full for the Full preset).
Path nefFallbackPath(long rawW, long rawH, Pst preset, std::uint32_t targetLongEdge);

} // namespace pipe_test
